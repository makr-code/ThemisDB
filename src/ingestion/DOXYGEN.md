# INGESTION DOXYGEN

Author: ThemisDB Contributors
Created: 2026-09-20
Last Updated: 2026-12-11
Status: active
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot coding agent"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: level1
SOT_Domain: module-behavior
Canonical_References: include/ingestion/; src/ingestion/; tests/ingestion/; benchmarks/ingestion/
source: include/ingestion/; src/ingestion/; tests/ingestion/; benchmarks/ingestion/
source_class: generated
source_weight: 60

> Exact model backend not verifiable from final document text alone.

## Source
- This file is generated from module-scoped Doxygen XML.
- XML index (relative to the artifact output root): `ingestion/xml/index.xml`
- Warnings log (relative to the artifact output root): `ingestion/doxygen-warnings.log`

## Structure Metrics
- C/C++ Files (scanned): 118
- Compounds: 403
- Classes/Structs: 226
- Namespaces: 49
- File Compounds: 118

## Namespaces
- @053275026367156327313071342171356371255117054131
- @057102000374021077060337061244104273127035171116
- @073266053157053022334107205022213340374003162204
- @106302043106256010054140157243057225360062344077
- @205212375023141014205160355357163255126343175276
- @210077011251070153372201252342263114266103363246
- @216377310020143371064106262203201005132376151064
- @227120117223372335010305104346376204232063270303
- @234122111377256045170046311111017010114330145320
- @240272376126235025055012327144132203050101113302
- @275023062057074175121006153352370312213055044206
- @355245250225045221023036120024162317164233312012
- benchmark
- std
- std::chrono_literals
- testing
- themis
- themis::bench
- themis::bench::inrg
- themis::content
- themis::errors
- themis::governance
- themis::ingestion
- themis::ingestion::@013333037301060347031022252257110173233247026320
- themis::ingestion::@017121245205325200211004264345035361143366246151
- themis::ingestion::@032311365074303112272073360304122366257043156100
- themis::ingestion::@046272371216242073303006156255004057314342217101
- themis::ingestion::@052376160166253331366123145210151307041156116064
- themis::ingestion::@055255030141245232145303240173211257264331071323
- themis::ingestion::@061247244057215045321335014115234235040036051050
- themis::ingestion::@070300164143244231122302076054376173026322260011
- themis::ingestion::@102267103224174225076037147113130100217350263035
- themis::ingestion::@143305117252256154062153212370175270075113223250
- themis::ingestion::@177004250215050061313136107263252332102212202121
- themis::ingestion::@204375311121103036223256123243014202005056134130
- themis::ingestion::@230014342041377256015174306330040100245134147233
- themis::ingestion::@236050045031136370252051335040363173306310245366
- themis::ingestion::@275201031044070076267316251347046272361017073067
- themis::ingestion::@320165327024324011372034140105123030213237305052
- themis::ingestion::@343167002007343003042325030346062155034377346372
- themis::ingestion::@347330026206002132330304203336245016353125362162
- themis::ingestion::@355005007351227221033253040032217146333225142275
- themis::ingestion::@370277274370246022226102250257345270270237120310
- themis::ingestion::@372315150000231307166373161355347012166173261070
- themis::ingestion::builtin
- themis::ingestion::builtin::@202254333316150124147202140274371336343251227341
- themis::ingestion::builtin::@263012072113355371156173265076060046000174150032
- themis::ingestion::test
- themis::plugins

## Types
### Classes
- AllDimsFixture
- CanaryDeploymentManagerTest
- CheckpointTest
- DeonticExtractionFixture
- FSIngesterSchemaTest
- FakeBackend
- FileSystemIntegrationTest
- IngestionBuilderSchemaTest
- IngestionManagerSchemaE2ETest
- LegalLlmAdapterConfigTest
- LegalLlmAdapterJsonTest
- LegalLlmAdapterPhase1Test
- LlmAdapterFixture
- NullQualityObserver
- RecordingDocWriter
- RecordingGraphWriter
- RecordingVectorWriter
- RejectInvalidFalseTest
- StubAvailableBackend
- StubEmbeddingBackend
- StubPluginConnector
- ThrowingBackend
- themis::ingestion::AdaptiveRateLimiter
- themis::ingestion::AgenticReferenceValidator
- themis::ingestion::BehoerdenMapper
- themis::ingestion::BescheidExtractor
- themis::ingestion::BoundedQueue
- themis::ingestion::CanaryDeploymentManager
- themis::ingestion::CdcConnector
- themis::ingestion::CdcConnector::Impl
- themis::ingestion::CheckpointStore
- themis::ingestion::ConnectorPluginRegistry
- themis::ingestion::ConsistentHashRing
- themis::ingestion::CrossDocumentLinker
- themis::ingestion::DatabaseConnector
- themis::ingestion::DatabaseConnector::Impl
- themis::ingestion::DeonticExtractor
- themis::ingestion::DiagnosticEmitter
- themis::ingestion::DocumentStoreSinkAdapter
- themis::ingestion::EntityNormalizer
- themis::ingestion::FileSystemIngester
- themis::ingestion::FileSystemIngester::Impl
- themis::ingestion::GenericApiConnector
- themis::ingestion::GenericApiConnector::Impl
- themis::ingestion::GesetzParser
- themis::ingestion::GraphStoreSinkAdapter
- themis::ingestion::HuggingFaceConnector
- themis::ingestion::HuggingFaceConnector::Impl
- themis::ingestion::IDocWriter
- themis::ingestion::IEmbeddingBackend
- themis::ingestion::IFormatExtractor
- themis::ingestion::IFormatExtractorFactory
- themis::ingestion::IGraphWriter
- themis::ingestion::IIngestionQualityObserver
- themis::ingestion::IIngestionStep
- themis::ingestion::IIngestionWorkerNode
- themis::ingestion::ILeaderElection
- themis::ingestion::IOAuthTokenManager
- themis::ingestion::IPersistentVectorWriter
- themis::ingestion::ISharedCheckpointStore
- themis::ingestion::ISourceConnector
- themis::ingestion::ITensorCoreBridge
- themis::ingestion::ITensorDecompositionBackend
- themis::ingestion::ITextGenerationBackend
- themis::ingestion::ITextGenerationBackendAware
- themis::ingestion::IVectorWriter
- themis::ingestion::InMemoryDocWriter
- themis::ingestion::InMemoryGraphWriter
- themis::ingestion::InMemorySharedCheckpointStore
- themis::ingestion::InMemoryTensorCoreBridge
- themis::ingestion::InMemoryVectorWriter
- themis::ingestion::InProcessLeaderElection
- themis::ingestion::InProcessWorkerNode
- themis::ingestion::IngestionAdminApi
- themis::ingestion::IngestionBuilder
- themis::ingestion::IngestionCoordinator
- themis::ingestion::IngestionLineageStore
- themis::ingestion::IngestionManager
- themis::ingestion::IngestionManager::Impl
- themis::ingestion::IngestionMetricsExporter
- themis::ingestion::IngestionQualityJudge
- themis::ingestion::KafkaConnector
- themis::ingestion::KafkaConnector::Impl
- themis::ingestion::LegalEntityExport
- themis::ingestion::LegalLlmAdapter
- themis::ingestion::NullEmbeddingBackend
- themis::ingestion::NullTensorDecompositionBackend
- themis::ingestion::NullTextGenerationBackend
- themis::ingestion::NullTokenManager
- themis::ingestion::OAuthRefreshExpiredError
- themis::ingestion::OAuthTokenManager
- themis::ingestion::ObjectStorageConnector
- themis::ingestion::ObjectStorageConnector::Impl
- themis::ingestion::RateLimiterPool
- themis::ingestion::ReIngestionController
- themis::ingestion::ReindexDecisionEngine
- themis::ingestion::RelationBuilder
- themis::ingestion::ResourceMonitor
- themis::ingestion::S3Connector
- themis::ingestion::S3Connector::Impl
- themis::ingestion::SemanticValidator
- themis::ingestion::StepRegistry
- themis::ingestion::StepRegistry::Impl
- themis::ingestion::TemporalExtractor
- themis::ingestion::TokenBucket
- themis::ingestion::VectorIndexSinkAdapter
- themis::ingestion::WebCrawlerConnector
- themis::ingestion::WebCrawlerConnector::Impl
- themis::ingestion::WorkStealingPool
- themis::ingestion::WorkflowEngine
- themis::ingestion::WorkflowEngine::Impl
- themis::ingestion::builtin::BaseEntityAssemblerStep
- themis::ingestion::builtin::ChunkEmbedStep
- themis::ingestion::builtin::ChunkTextStep
- themis::ingestion::builtin::ChunkTtDecomposeStep
- themis::ingestion::builtin::DecompressStep
- themis::ingestion::builtin::DeonticStep
- themis::ingestion::builtin::FormatParseStepBase
- themis::ingestion::builtin::LegalMetadataStep
- themis::ingestion::builtin::LegalReferenceExtractorStep
- themis::ingestion::builtin::LlmExtractStep
- themis::ingestion::builtin::NerDeStep
- themis::ingestion::builtin::ParseArchiveStep
- themis::ingestion::builtin::ParseAudioStep
- themis::ingestion::builtin::ParseImageStep
- themis::ingestion::builtin::ParseOfficeStep
- themis::ingestion::builtin::ParsePdfStep
- themis::ingestion::builtin::ParseTextStep

### Structs
- themis::bench::inrg::IngestBuffer
- themis::bench::inrg::IngestQuota
- themis::bench::inrg::IngestRow
- themis::bench::inrg::MockWal
- themis::ingestion::AdaptiveRateLimiter::Stats
- themis::ingestion::AdaptiveRateLimiterConfig
- themis::ingestion::BaseEntity
- themis::ingestion::BaseEntitySet
- themis::ingestion::BescheidEntity
- themis::ingestion::BinaryConverter
- themis::ingestion::BoundedQueue::EnqueueResult
- themis::ingestion::CanaryDeploymentManager::QueryRecord
- themis::ingestion::CanaryMetrics
- themis::ingestion::CdcConnector::CdcEvent
- themis::ingestion::ChunkingMetadata
- themis::ingestion::DeonticExtraction
- themis::ingestion::DeonticObligation
- themis::ingestion::DiagnosticIncident
- themis::ingestion::DocumentValidationResult
- themis::ingestion::DocumentValidationViolation
- themis::ingestion::EmbeddingMetadata
- themis::ingestion::EntityNormalizerConfig
- themis::ingestion::EntityProvenance
- themis::ingestion::EntityRelation
- themis::ingestion::ErrorContext
- themis::ingestion::ErrorEscapeValveConfig
- themis::ingestion::ExtractedEntity
- themis::ingestion::ExtractionContext
- themis::ingestion::FailSafeContract
- themis::ingestion::FileFilter
- themis::ingestion::FileManifest
- themis::ingestion::FilePattern
- themis::ingestion::FormatExtractResult
- themis::ingestion::GeoFeature
- themis::ingestion::GesetzHierarchy
- themis::ingestion::GesetzNode
- themis::ingestion::HttpResponse
- themis::ingestion::IndexSchema
- themis::ingestion::IngestionBuilder::Opts
- themis::ingestion::IngestionCheckpoint
- themis::ingestion::IngestionCoordinator::CoordinatorMetrics
- themis::ingestion::IngestionCoordinatorConfig
- themis::ingestion::IngestionError
- themis::ingestion::IngestionJudgeConfig
- themis::ingestion::IngestionLineageRecord
- themis::ingestion::IngestionManager::Impl::ByteWindowTracker
- themis::ingestion::IngestionManager::Impl::FilesystemWorkflowPublication
- themis::ingestion::IngestionMetrics
- themis::ingestion::IngestionQualityReport
- themis::ingestion::IngestionReport
- themis::ingestion::IngestionSinkBundle
- themis::ingestion::IngestionStats
- themis::ingestion::LeaderLease
- themis::ingestion::LegalExtractionResult
- themis::ingestion::LegalIngestionConfig
- themis::ingestion::LegalProvision
- themis::ingestion::LegalQualityGates
- themis::ingestion::LegalReference
- themis::ingestion::LlmAdapterConfig
- themis::ingestion::NodeInfo
- themis::ingestion::OAuthConfig
- themis::ingestion::OCRConfig
- themis::ingestion::QualityCheckTimeoutConfig
- themis::ingestion::QualityGateConfig
- themis::ingestion::QualityGateResult
- themis::ingestion::QuarantineEntry
- themis::ingestion::QueueItemSize
- themis::ingestion::QueueItemSize< TestItem >
- themis::ingestion::QueueItemSize< std::string >
- themis::ingestion::QueueResourceLimitConfig
- themis::ingestion::QueueResourceStats
- themis::ingestion::RateLimitConfig
- themis::ingestion::RateLimitInfo
- themis::ingestion::ReIngestionController::RunResult
- themis::ingestion::ReferenceValidationReport
- themis::ingestion::ReferenceValidationResult
- themis::ingestion::ReindexDecision
- themis::ingestion::RelationBuilderConfig
- themis::ingestion::ResourceExhaustionAlert
- themis::ingestion::RetryConfig
- themis::ingestion::SchemaConfig
- themis::ingestion::SchemaFieldRule
- themis::ingestion::SemanticValidationResult
- themis::ingestion::SourceConfig
- themis::ingestion::SourcePreview
- themis::ingestion::SourceStatus
- themis::ingestion::StepConfig
- themis::ingestion::StepPluginManifest
- themis::ingestion::StepRegistry::Impl::Entry
- themis::ingestion::TableRow
- themis::ingestion::TemporalValidity
- themis::ingestion::TensorCoreRecord
- themis::ingestion::TestItem
- themis::ingestion::TextChunk
- themis::ingestion::VectorRecord
- themis::ingestion::VectorWriteContext
- themis::ingestion::WorkStealingPool::WorkerDeque
- themis::ingestion::WorkflowProfile

## Notes
- This is a derived artifact. Do not manually edit semantic content.
- Exact model backend is not verifiable from the generated document.
- Regenerate with `python3 scripts/generate_module_doxygen_xml.py --repo-root . --modules ingestion --output-root build/module-doxygen --manifest build/module-doxygen/manifest.json --summary-md build/module-doxygen/summary.md --write-module-markdown`.

## Detailed Function Documentation (Soll-Ist)
- Functions extracted: 2090

### AllDimsFixture

#### `void SetUp(const benchmark::State &) override`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:403
- Brief: n/a
- Parameters:
  - `<unnamed>` (const benchmark::State &): n/a

#### `void TearDown(const benchmark::State &) override`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:410
- Brief: n/a
- Parameters:
  - `<unnamed>` (const benchmark::State &): n/a

### CanaryDeploymentManagerTest

#### `CanaryMetrics CreateBaselineMetrics()`
- Source: `tests/ingestion/test_canary_deployment_manager.cpp`:23
- Brief: n/a
- Parameters: none

### CheckpointTest

#### `void SetUp() override`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:40
- Brief: n/a
- Parameters: none

#### `void TearDown() override`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:44
- Brief: n/a
- Parameters: none

### DeonticExtractionFixture

#### `void SetUp(const benchmark::State &) override`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:94
- Brief: n/a
- Parameters:
  - `<unnamed>` (const benchmark::State &): n/a

#### `void TearDown(const benchmark::State &) override`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:98
- Brief: n/a
- Parameters:
  - `<unnamed>` (const benchmark::State &): n/a

### FSIngesterSchemaTest

#### `void SetUp() override`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:164
- Brief: n/a
- Parameters: none

#### `void TearDown() override`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:169
- Brief: n/a
- Parameters: none

### FakeBackend

#### `FakeBackend(std::string resp)`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:66
- Brief: n/a
- Parameters:
  - `resp` (std::string): n/a

#### `std::string description() const override`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:71
- Brief: Human-readable description of the backend for logging.
- Parameters: none
- Details: Example: "llama.cpp/mistral-7b-Q4_K_M + legal-lora-v2"

#### `std::string generate(const std::string &, int, double, const std::string &) override`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:67
- Brief: Generate text from a prompt.
- Parameters:
  - `prompt` (const std::string &): The full prompt string (already assembled by caller).
  - `max_tokens` (int): Maximum number of tokens to generate.
  - `temperature` (double): Sampling temperature (lower = more deterministic).
  - `lora_adapter` (const std::string &): Optional LoRA adapter identifier / path. Empty string means no adapter.
- Return: Generated text. On unrecoverable error, implementations SHOULD return an empty string rather than throwing, so the ingestion pipeline can degrade gracefully. Exceptions are caught and wrapped by LegalLlmAdapter.
- Details: prompt The full prompt string (already assembled by caller). max_tokens Maximum number of tokens to generate. temperature Sampling temperature (lower = more deterministic). lora_adapter Optional LoRA adapter identifier / path. Empty string means no adapter. Generated text. On unrecoverable error, implementations SHOULD return an empty string rather than throwing, so the ingestion pipeline can degrade gracefully. Exceptions are caught and wrapped by LegalLlmAdapter.

#### `bool isAvailable() const override`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:70
- Brief: Check whether a real backend is available at this moment.
- Parameters: none
- Details: Returns true when the underlying backend is configured and ready for inference (e.g. model loaded, GPU memory available). Returns false during warm-up or when the model has not been configured.

### FileSystemIntegrationTest

#### `void SetUp() override`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:85
- Brief: n/a
- Parameters: none

#### `void TearDown() override`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:89
- Brief: n/a
- Parameters: none

### IngestionBuilderSchemaTest

#### `void SetUp() override`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:483
- Brief: n/a
- Parameters: none

#### `void TearDown() override`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:488
- Brief: n/a
- Parameters: none

### IngestionManagerSchemaE2ETest

#### `void SetUp() override`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:306
- Brief: n/a
- Parameters: none

#### `void TearDown() override`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:311
- Brief: n/a
- Parameters: none

### LlmAdapterFixture

#### `void SetUp(const benchmark::State &) override`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:187
- Brief: n/a
- Parameters:
  - `<unnamed>` (const benchmark::State &): n/a

#### `void TearDown(const benchmark::State &) override`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:194
- Brief: n/a
- Parameters:
  - `<unnamed>` (const benchmark::State &): n/a

### NullQualityObserver

#### `void onQualityEvaluated(const std::string &, const IngestionQualityReport &) noexcept override`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:265
- Brief: Called after every quality evaluation (pass or fail).
- Parameters:
  - `doc_id` (const std::string &): Source URI or generated document identifier.
  - `report` (const IngestionQualityReport &): Full quality report for this pass.
- Details: doc_id Source URI or generated document identifier. report Full quality report for this pass.

#### `void onReIngestionComplete(const std::string &, int, bool) noexcept override`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:269
- Brief: Called after a re-ingestion pass finishes.
- Parameters:
  - `doc_id` (const std::string &): Document identifier.
  - `attempt` (int): 1-based attempt counter.
  - `improved` (bool): True when the overall_score improved compared to the previous pass; false when score stayed the same or fell.
- Details: doc_id Document identifier. attempt 1-based attempt counter. improved True when the overall_score improved compared to the previous pass; false when score stayed the same or fell.

#### `void onReIngestionTriggered(const std::string &, int, const std::vector< std::string > &) noexcept override`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:267
- Brief: Called just before a re-ingestion pass is launched.
- Parameters:
  - `doc_id` (const std::string &): Document being re-ingested.
  - `attempt` (int): 1-based attempt counter.
  - `reasons` (const std::vector< std::string > &): Which dimension thresholds were not met.
- Details: doc_id Document being re-ingested. attempt 1-based attempt counter. reasons Which dimension thresholds were not met.

### RecordingDocWriter

#### `RecordingDocWriter(bool fail=false)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:146
- Brief: n/a
- Parameters:
  - `fail` (bool): n/a

#### `themis::Result< std::string > writeDocument(const BaseEntitySet &entity_set, const std::string &collection) override`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:148
- Brief: Write Document.
- Parameters:
  - `entity_set` (const BaseEntitySet &): Input parameter.
  - `collection` (const std::string &): Input parameter.
- Return: Return value.
- Details: entity_set Input parameter. collection Input parameter. Return value. Calls: lock(), std::to_string(), serializeEntitySet().

### RecordingGraphWriter

#### `RecordingGraphWriter(bool fail=false, std::string failure_message="injected graph failure")`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:102
- Brief: n/a
- Parameters:
  - `fail` (bool): n/a
  - `failure_message` (std::string): n/a

#### `themis::Result< void > write(const BaseEntitySet &entity_set) override`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:107
- Brief: Convenience method: write an entire BaseEntitySet.
- Parameters:
  - `entity_set` (const BaseEntitySet &): Input parameter.
- Return: Return value.
- Details: Write. Calls writeEntities() + writeRelations() in order. entity_set Input parameter. Return value. Calls: writeEntities(), writeRelations().

### RecordingVectorWriter

#### `RecordingVectorWriter(bool fail=false)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:125
- Brief: n/a
- Parameters:
  - `fail` (bool): n/a

#### `themis::Result< void > writeVectors(const std::vector< VectorRecord > &records, const VectorWriteContext &context) override`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:127
- Brief: Write Vectors.
- Parameters:
  - `records` (const std::vector< VectorRecord > &): Input parameter.
  - `context` (const VectorWriteContext &): n/a
- Return: Return value.
- Details: records Input parameter. Return value. Calls: lock().

### RejectInvalidFalseTest

#### `void SetUp() override`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:597
- Brief: n/a
- Parameters: none

#### `void TearDown() override`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:602
- Brief: n/a
- Parameters: none

### StubAvailableBackend

#### `StubAvailableBackend(const std::string &response=R"( {"deontic_category":"obligation","confidence":0.9,"entities":[],"obligations":[]})")`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:56
- Brief: n/a
- Parameters:
  - `response` (const std::string &): n/a

#### `std::string description() const override`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:68
- Brief: Human-readable description of the backend for logging.
- Parameters: none
- Details: Example: "llama.cpp/mistral-7b-Q4_K_M + legal-lora-v2"

#### `std::string generate(const std::string &, int, double, const std::string &) override`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:59
- Brief: Generate text from a prompt.
- Parameters:
  - `prompt` (const std::string &): The full prompt string (already assembled by caller).
  - `max_tokens` (int): Maximum number of tokens to generate.
  - `temperature` (double): Sampling temperature (lower = more deterministic).
  - `lora_adapter` (const std::string &): Optional LoRA adapter identifier / path. Empty string means no adapter.
- Return: Generated text. On unrecoverable error, implementations SHOULD return an empty string rather than throwing, so the ingestion pipeline can degrade gracefully. Exceptions are caught and wrapped by LegalLlmAdapter.
- Details: prompt The full prompt string (already assembled by caller). max_tokens Maximum number of tokens to generate. temperature Sampling temperature (lower = more deterministic). lora_adapter Optional LoRA adapter identifier / path. Empty string means no adapter. Generated text. On unrecoverable error, implementations SHOULD return an empty string rather than throwing, so the ingestion pipeline can degrade gracefully. Exceptions are caught and wrapped by LegalLlmAdapter.

#### `bool isAvailable() const override`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:67
- Brief: Check whether a real backend is available at this moment.
- Parameters: none
- Details: Returns true when the underlying backend is configured and ready for inference (e.g. model loaded, GPU memory available). Returns false during warm-up or when the model has not been configured.

### StubEmbeddingBackend

#### `StubEmbeddingBackend(int dims=4)`
- Source: `tests/ingestion/test_ingestion_builtin_steps_v14.cpp`:224
- Brief: n/a
- Parameters:
  - `dims` (int): n/a

#### `std::string description() const override`
- Source: `tests/ingestion/test_ingestion_builtin_steps_v14.cpp`:230
- Brief: Human-readable backend description for logging.
- Parameters: none
- Details: Example: "multilingual-E5-base ONNX (768-d)"

#### `int dimensions() const override`
- Source: `tests/ingestion/test_ingestion_builtin_steps_v14.cpp`:228
- Brief: Number of dimensions in the embedding vector.
- Parameters: none

#### `std::vector< float > embed(const std::string &) override`
- Source: `tests/ingestion/test_ingestion_builtin_steps_v14.cpp`:225
- Brief: Compute a dense embedding for text.
- Parameters:
  - `text` (const std::string &): Input text snippet (UTF-8).
- Return: Dense embedding vector of dimensions() floats. Returns an empty vector on error; callers should check isAvailable() before calling.
- Details: text Input text snippet (UTF-8). Dense embedding vector of dimensions() floats. Returns an empty vector on error; callers should check isAvailable() before calling.

#### `bool isAvailable() const override`
- Source: `tests/ingestion/test_ingestion_builtin_steps_v14.cpp`:229
- Brief: Return true when the backend is ready for inference.
- Parameters: none

### StubPluginConnector

#### `StubPluginConnector(int doc_count=3, bool init_ok=true, bool available=true)`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:36
- Brief: n/a
- Parameters:
  - `doc_count` (int): n/a
  - `init_ok` (bool): n/a
  - `available` (bool): n/a

#### `size_t getDocumentCount() const override`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:48
- Brief: Get total number of documents available.
- Parameters: none
- Return: Document count (0 if unknown)
- Details: Document count (0 if unknown)

#### `IngestionStats ingest(const std::string &, ProgressCallback cb) override`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:52
- Brief: Ingest documents from source.
- Parameters:
  - `target_collection` (const std::string &): Target collection name
  - `progress_callback` (ProgressCallback): Progress callback
- Return: Ingestion statistics
- Details: target_collection Target collection name progress_callback Progress callback Ingestion statistics

#### `bool initialize(const SourceConfig &cfg) override`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:41
- Brief: Initialize the connector.
- Parameters:
  - `config` (const SourceConfig &): Source configuration
- Return: true if initialization successful
- Details: config Source configuration true if initialization successful

#### `bool isAvailable() const override`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:46
- Brief: Check if source is available.
- Parameters: none
- Return: true if source can be accessed
- Details: true if source can be accessed

### ThrowingBackend

#### `std::string description() const override`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:79
- Brief: Human-readable description of the backend for logging.
- Parameters: none
- Details: Example: "llama.cpp/mistral-7b-Q4_K_M + legal-lora-v2"

#### `std::string generate(const std::string &, int, double, const std::string &) override`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:75
- Brief: Generate text from a prompt.
- Parameters:
  - `prompt` (const std::string &): The full prompt string (already assembled by caller).
  - `max_tokens` (int): Maximum number of tokens to generate.
  - `temperature` (double): Sampling temperature (lower = more deterministic).
  - `lora_adapter` (const std::string &): Optional LoRA adapter identifier / path. Empty string means no adapter.
- Return: Generated text. On unrecoverable error, implementations SHOULD return an empty string rather than throwing, so the ingestion pipeline can degrade gracefully. Exceptions are caught and wrapped by LegalLlmAdapter.
- Details: prompt The full prompt string (already assembled by caller). max_tokens Maximum number of tokens to generate. temperature Sampling temperature (lower = more deterministic). lora_adapter Optional LoRA adapter identifier / path. Empty string means no adapter. Generated text. On unrecoverable error, implementations SHOULD return an empty string rather than throwing, so the ingestion pipeline can degrade gracefully. Exceptions are caught and wrapped by LegalLlmAdapter.

#### `bool isAvailable() const override`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:78
- Brief: Check whether a real backend is available at this moment.
- Parameters: none
- Details: Returns true when the underlying backend is configured and ready for inference (e.g. model loaded, GPU memory available). Returns false during warm-up or when the model has not been configured.

### bench_ingestion_dedicated_gates.cpp

#### `BENCHMARK_MAIN()`
- Source: `benchmarks/ingestion/bench_ingestion_dedicated_gates.cpp`:169
- Brief: n/a
- Parameters: none

#### `void BM_IN_BM_01_IngestThroughput(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_dedicated_gates.cpp`:102
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_IN_BM_02_BackpressureRTT(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_dedicated_gates.cpp`:120
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_IN_BM_03_SchemaValidation(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_dedicated_gates.cpp`:140
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_IN_BM_04_DLQEnqueue(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_dedicated_gates.cpp`:156
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `MinTime(1.0) -> UseRealTime()`
- Source: `benchmarks/ingestion/bench_ingestion_dedicated_gates.cpp`:133
- Brief: n/a
- Parameters:
  - `0` (1.): n/a

#### `Threads(8) -> MinTime(1.0) ->UseRealTime()`
- Source: `benchmarks/ingestion/bench_ingestion_dedicated_gates.cpp`:112
- Brief: n/a
- Parameters:
  - `<unnamed>` (8): n/a

### bench_ingestion_extraction.cpp

#### `Arg(1) -> Arg(10) ->Arg(100) ->Arg(1000) ->Unit(benchmark::kMicrosecond)`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:158
- Brief: n/a
- Parameters:
  - `<unnamed>` (1): n/a

#### `Arg(100) -> Arg(500) ->Arg(1000) ->Unit(benchmark::kMicrosecond)`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:245
- Brief: n/a
- Parameters:
  - `<unnamed>` (100): n/a

#### `BENCHMARK(BM_CheckpointStore) -> Arg(1) ->Arg(4) ->Arg(16) ->Arg(64)`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:300
- Brief: n/a
- Parameters:
  - `<unnamed>` (BM_CheckpointStore): n/a

#### `BENCHMARK(BM_DetectBinaryMimeType)`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:273
- Brief: n/a
- Parameters:
  - `<unnamed>` (BM_DetectBinaryMimeType): n/a

#### `BENCHMARK_DEFINE_F(DeonticExtractionFixture, BatchExtraction_Scaling)(benchmark`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:135
- Brief: n/a
- Parameters:
  - `<unnamed>` (DeonticExtractionFixture): n/a
  - `<unnamed>` (BatchExtraction_Scaling): n/a

#### `BENCHMARK_DEFINE_F(LlmAdapterFixture, ExtractorFn_Throughput)(benchmark`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:225
- Brief: n/a
- Parameters:
  - `<unnamed>` (LlmAdapterFixture): n/a
  - `<unnamed>` (ExtractorFn_Throughput): n/a

#### `BENCHMARK_F(DeonticExtractionFixture, ExtractEntities_FullDocument)(benchmark`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:174
- Brief: n/a
- Parameters:
  - `<unnamed>` (DeonticExtractionFixture): n/a
  - `<unnamed>` (ExtractEntities_FullDocument): n/a

#### `BENCHMARK_F(DeonticExtractionFixture, LongText_MultiParagraph)(benchmark`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:163
- Brief: n/a
- Parameters:
  - `<unnamed>` (DeonticExtractionFixture): n/a
  - `<unnamed>` (LongText_MultiParagraph): n/a

#### `BENCHMARK_F(DeonticExtractionFixture, SingleSentence_AllCategories)(benchmark`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:119
- Brief: n/a
- Parameters:
  - `<unnamed>` (DeonticExtractionFixture): n/a
  - `<unnamed>` (SingleSentence_AllCategories): n/a

#### `BENCHMARK_F(DeonticExtractionFixture, SingleSentence_Obligation)(benchmark`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:107
- Brief: n/a
- Parameters:
  - `<unnamed>` (DeonticExtractionFixture): n/a
  - `<unnamed>` (SingleSentence_Obligation): n/a

#### `BENCHMARK_F(LlmAdapterFixture, BuildExtractorFn)(benchmark`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:203
- Brief: n/a
- Parameters:
  - `<unnamed>` (LlmAdapterFixture): n/a
  - `<unnamed>` (BuildExtractorFn): n/a

#### `BENCHMARK_F(LlmAdapterFixture, BuildExtractor_Factory)(benchmark`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:215
- Brief: n/a
- Parameters:
  - `<unnamed>` (LlmAdapterFixture): n/a
  - `<unnamed>` (BuildExtractor_Factory): n/a

#### `void BM_CheckpointStore(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:277
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_DetectBinaryMimeType(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:250
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a

#### `std::string resolveCompileTimeLlmModelPath()`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:40
- Brief: n/a
- Parameters: none

#### `std::string resolveLlmModelPath()`
- Source: `benchmarks/ingestion/bench_ingestion_extraction.cpp`:56
- Brief: n/a
- Parameters: none

### bench_ingestion_kv.cpp

#### `BENCHMARK_MAIN()`
- Source: `benchmarks/ingestion/bench_ingestion_kv.cpp`:126
- Brief: n/a
- Parameters: none

### bench_ingestion_quality_judge.cpp

#### `Arg(0) -> Arg(5) ->Arg(20) ->Arg(100) ->Unit(benchmark::kMicrosecond)`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:545
- Brief: n/a
- Parameters:
  - `<unnamed>` (0): n/a

#### `Arg(1) -> Arg(10) ->Arg(50) ->Arg(200) ->Arg(1000) ->Unit(benchmark::kMicrosecond)`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:499
- Brief: n/a
- Parameters:
  - `<unnamed>` (1): n/a

#### `BENCHMARK(BM_QJ01_EvaluateNullBackend) -> Unit(benchmark::kMicrosecond)`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:350
- Brief: n/a
- Parameters:
  - `<unnamed>` (BM_QJ01_EvaluateNullBackend): n/a

#### `BENCHMARK(BM_QJ02_EvaluateSingleDimension) -> Unit(benchmark::kMicrosecond)`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:385
- Brief: n/a
- Parameters:
  - `<unnamed>` (BM_QJ02_EvaluateSingleDimension): n/a

#### `BENCHMARK(BM_QJ04_EvaluateSparseContext) -> Unit(benchmark::kMicrosecond)`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:461
- Brief: n/a
- Parameters:
  - `<unnamed>` (BM_QJ04_EvaluateSparseContext): n/a

#### `BENCHMARK(BM_QJ07_ObserverDispatch_Zero) -> Unit(benchmark::kMicrosecond)`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:579
- Brief: n/a
- Parameters:
  - `<unnamed>` (BM_QJ07_ObserverDispatch_Zero): n/a

#### `BENCHMARK(BM_QJ09_SetConfig) -> Unit(benchmark::kNanosecond)`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:650
- Brief: n/a
- Parameters:
  - `<unnamed>` (BM_QJ09_SetConfig): n/a

#### `BENCHMARK(BM_QJ10_ConstructDestruct) -> Unit(benchmark::kNanosecond)`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:678
- Brief: n/a
- Parameters:
  - `<unnamed>` (BM_QJ10_ConstructDestruct): n/a

#### `BENCHMARK_F(AllDimsFixture, QJ03_EvaluateAllDimensions)(benchmark`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:421
- Brief: n/a
- Parameters:
  - `<unnamed>` (AllDimsFixture): n/a
  - `<unnamed>` (QJ03_EvaluateAllDimensions): n/a

#### `BENCHMARK_MAIN()`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:726
- Brief: n/a
- Parameters: none

#### `void BM_QJ01_EvaluateNullBackend(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:336
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a
- Details: Measures the overhead of evaluate() when the backend is unavailable. This is the "fail-open" guard path: the judge returns immediately with all scores = -1.0 and passed = true. No prompt building, no parsing. Expected: < 1 µs (branch + struct initialisation only).

#### `void BM_QJ02_EvaluateSingleDimension(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:363
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a
- Details: Measures the full evaluate() path with exactly one dimension active. Captures: prompt building (completeness), generate() stub call, parseScore(), parseRationale(), parseBulletList(), overall aggregation. Expected: < 10 µs (string ops + stub call overhead).

#### `void BM_QJ04_EvaluateSparseContext(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:440
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a
- Details: When the document is too short or has too few entities the judge skips all LLM calls and returns immediately (fail-open). Identical performance target to QJ01.

#### `void BM_QJ05_EvaluateEntityScaling(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:474
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a
- Details: Measures how evaluate() overhead grows with the number of extracted entities. The entity summary (up to 30 labels) and relation summary are embedded in prompts — this test quantifies the string-formatting cost at scale. Argument: entity count per document.

#### `void BM_QJ06_EvaluateBulletListParsing(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:510
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a
- Details: Measures the overhead of parseBulletList() when the LLM response contains many missing-entity and hint entries. This is the worst-case parser path.

#### `void BM_QJ07_ObserverDispatch_Zero(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:556
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a
- Details: Baseline: evaluate() with no observers attached. Measures the pure judge overhead without any notification cost.

#### `void BM_QJ08_ObserverDispatch_N(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:592
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a
- Details: Measures the overhead of notifying N attached observers per evaluation. The observer implementation is a no-op to isolate the dispatch cost (lock acquisition + snapshot copy + virtual call loop). Argument: number of observers.

#### `void BM_QJ09_SetConfig(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:632
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a
- Details: Measures the cost of mutating a judge's configuration at runtime. In production this happens at most once per configuration reload cycle. Expected: < 500 ns (plain struct copy, no allocation).

#### `void BM_QJ10_ConstructDestruct(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:666
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a
- Details: Measures the overhead of constructing and immediately destroying an IngestionQualityJudge. In production the judge is created once per IngestionManager lifetime, so this is not on the critical path — it serves as a sanity check that there are no hidden allocations in the constructor. Expected: < 1 µs.

#### `void BM_QJ11_FeedbackLoopJudgeOnly(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:692
- Brief: n/a
- Parameters:
  - `state` (benchmark::State &): n/a
- Details: Simulates the quality-judge side of the re-ingestion feedback loop (motivated by CRAG, Yan et al., ICLR 2024) without involving the WorkflowEngine — useful for isolating the judge's contribution to end-to-end latency as the number of re-evaluation passes grows. Argument: number of evaluate() passes in the loop.

#### `ExtractionContext makeCtx(const std::string &raw_text, size_t entity_count=1)`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:275
- Brief: Build a minimal but valid ExtractionContext with entity_count entities.
- Parameters:
  - `raw_text` (const std::string &): n/a
  - `entity_count` (size_t): n/a

#### `std::string makeScoredResponse(double score, const std::string &extra="")`
- Source: `benchmarks/ingestion/bench_ingestion_quality_judge.cpp`:315
- Brief: Standard scored response format expected by the parser.
- Parameters:
  - `score` (double): n/a
  - `extra` (const std::string &): n/a

### bench_ingestion_release_gates.cpp

#### `BENCHMARK_MAIN()`
- Source: `benchmarks/ingestion/bench_ingestion_release_gates.cpp`:324
- Brief: n/a
- Parameters: none

### test_canary_deployment_manager.cpp

#### `TEST_F(CanaryDeploymentManagerTest, CANARY_01_StartPhaseAndRecordQueries)`
- Source: `tests/ingestion/test_canary_deployment_manager.cpp`:39
- Brief: n/a
- Parameters:
  - `<unnamed>` (CanaryDeploymentManagerTest): n/a
  - `<unnamed>` (CANARY_01_StartPhaseAndRecordQueries): n/a
- Details: TestCANARY-01: Start phase and record queries

#### `TEST_F(CanaryDeploymentManagerTest, CANARY_02_QualityGatePasses)`
- Source: `tests/ingestion/test_canary_deployment_manager.cpp`:59
- Brief: n/a
- Parameters:
  - `<unnamed>` (CanaryDeploymentManagerTest): n/a
  - `<unnamed>` (CANARY_02_QualityGatePasses): n/a
- Details: TestCANARY-02: Quality gate passes for good metrics

#### `TEST_F(CanaryDeploymentManagerTest, CANARY_03_QualityGateFailsRecallRegression)`
- Source: `tests/ingestion/test_canary_deployment_manager.cpp`:74
- Brief: n/a
- Parameters:
  - `<unnamed>` (CanaryDeploymentManagerTest): n/a
  - `<unnamed>` (CANARY_03_QualityGateFailsRecallRegression): n/a
- Details: TestCANARY-03: Quality gate fails for recall regression

#### `TEST_F(CanaryDeploymentManagerTest, CANARY_04_CanProgressWhenReady)`
- Source: `tests/ingestion/test_canary_deployment_manager.cpp`:90
- Brief: n/a
- Parameters:
  - `<unnamed>` (CanaryDeploymentManagerTest): n/a
  - `<unnamed>` (CANARY_04_CanProgressWhenReady): n/a
- Details: TestCANARY-04: Can progress when ready

#### `TEST_F(CanaryDeploymentManagerTest, CANARY_05_CannotProgressInsufficientQueries)`
- Source: `tests/ingestion/test_canary_deployment_manager.cpp`:111
- Brief: n/a
- Parameters:
  - `<unnamed>` (CanaryDeploymentManagerTest): n/a
  - `<unnamed>` (CANARY_05_CannotProgressInsufficientQueries): n/a
- Details: TestCANARY-05: Cannot progress with insufficient queries

#### `TEST_F(CanaryDeploymentManagerTest, CANARY_06_ProgressionFailsQualityGate)`
- Source: `tests/ingestion/test_canary_deployment_manager.cpp`:126
- Brief: n/a
- Parameters:
  - `<unnamed>` (CanaryDeploymentManagerTest): n/a
  - `<unnamed>` (CANARY_06_ProgressionFailsQualityGate): n/a
- Details: TestCANARY-06: Progression fails when quality gate doesn't pass

#### `TEST_F(CanaryDeploymentManagerTest, CANARY_07_RollbackSucceeds)`
- Source: `tests/ingestion/test_canary_deployment_manager.cpp`:142
- Brief: n/a
- Parameters:
  - `<unnamed>` (CanaryDeploymentManagerTest): n/a
  - `<unnamed>` (CANARY_07_RollbackSucceeds): n/a
- Details: TestCANARY-07: Rollback succeeds

#### `TEST_F(CanaryDeploymentManagerTest, CANARY_08_TrafficPercentage)`
- Source: `tests/ingestion/test_canary_deployment_manager.cpp`:152
- Brief: n/a
- Parameters:
  - `<unnamed>` (CanaryDeploymentManagerTest): n/a
  - `<unnamed>` (CANARY_08_TrafficPercentage): n/a
- Details: TestCANARY-08: Traffic percentage for each phase

#### `TEST_F(CanaryDeploymentManagerTest, CannotProgressFromProduction)`
- Source: `tests/ingestion/test_canary_deployment_manager.cpp`:227
- Brief: n/a
- Parameters:
  - `<unnamed>` (CanaryDeploymentManagerTest): n/a
  - `<unnamed>` (CannotProgressFromProduction): n/a
- Details: TestCannot progress from production phase

#### `TEST_F(CanaryDeploymentManagerTest, MetricsAggregation)`
- Source: `tests/ingestion/test_canary_deployment_manager.cpp`:207
- Brief: n/a
- Parameters:
  - `<unnamed>` (CanaryDeploymentManagerTest): n/a
  - `<unnamed>` (MetricsAggregation): n/a
- Details: TestMetrics aggregation with mixed query results

#### `TEST_F(CanaryDeploymentManagerTest, MinimumQueryCountPerPhase)`
- Source: `tests/ingestion/test_canary_deployment_manager.cpp`:263
- Brief: n/a
- Parameters:
  - `<unnamed>` (CanaryDeploymentManagerTest): n/a
  - `<unnamed>` (MinimumQueryCountPerPhase): n/a
- Details: TestMinimum query counts for phases

#### `TEST_F(CanaryDeploymentManagerTest, PhaseHistoryTracking)`
- Source: `tests/ingestion/test_canary_deployment_manager.cpp`:241
- Brief: n/a
- Parameters:
  - `<unnamed>` (CanaryDeploymentManagerTest): n/a
  - `<unnamed>` (PhaseHistoryTracking): n/a
- Details: TestPhase history tracking

#### `TEST_F(CanaryDeploymentManagerTest, QualityGateErrorRateIncrease)`
- Source: `tests/ingestion/test_canary_deployment_manager.cpp`:190
- Brief: n/a
- Parameters:
  - `<unnamed>` (CanaryDeploymentManagerTest): n/a
  - `<unnamed>` (QualityGateErrorRateIncrease): n/a
- Details: TestQuality gate with error rate increase

#### `TEST_F(CanaryDeploymentManagerTest, QualityGateLatencyRegression)`
- Source: `tests/ingestion/test_canary_deployment_manager.cpp`:174
- Brief: n/a
- Parameters:
  - `<unnamed>` (CanaryDeploymentManagerTest): n/a
  - `<unnamed>` (QualityGateLatencyRegression): n/a
- Details: TestQuality gate with latency regression

### test_ingestion_assembler_sinks.cpp

#### `TEST(EntityNormalizer, EN01_ChunkEntity_CanonicalId)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:171
- Brief: n/a
- Parameters:
  - `<unnamed>` (EntityNormalizer): n/a
  - `<unnamed>` (EN01_ChunkEntity_CanonicalId): n/a

#### `TEST(EntityNormalizer, EN02_LegalProvision_CanonicalId)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:183
- Brief: n/a
- Parameters:
  - `<unnamed>` (EntityNormalizer): n/a
  - `<unnamed>` (EN02_LegalProvision_CanonicalId): n/a

#### `TEST(EntityNormalizer, EN03_Person_CanonicalId)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:200
- Brief: n/a
- Parameters:
  - `<unnamed>` (EntityNormalizer): n/a
  - `<unnamed>` (EN03_Person_CanonicalId): n/a

#### `TEST(EntityNormalizer, EN04_Dedup_RemovesDuplicateById)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:210
- Brief: n/a
- Parameters:
  - `<unnamed>` (EntityNormalizer): n/a
  - `<unnamed>` (EN04_Dedup_RemovesDuplicateById): n/a

#### `TEST(EntityNormalizer, EN05_Dedup_KeepsHigherConfidence)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:224
- Brief: n/a
- Parameters:
  - `<unnamed>` (EntityNormalizer): n/a
  - `<unnamed>` (EN05_Dedup_KeepsHigherConfidence): n/a

#### `TEST(EntityNormalizer, EN06_MinConfidenceFilter)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:239
- Brief: n/a
- Parameters:
  - `<unnamed>` (EntityNormalizer): n/a
  - `<unnamed>` (EN06_MinConfidenceFilter): n/a

#### `TEST(EntityNormalizer, EN07_SourceFileIdBackfilled)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:253
- Brief: n/a
- Parameters:
  - `<unnamed>` (EntityNormalizer): n/a
  - `<unnamed>` (EN07_SourceFileIdBackfilled): n/a

#### `TEST(EntityNormalizer, EN08_Organization_CanonicalId)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:265
- Brief: n/a
- Parameters:
  - `<unnamed>` (EntityNormalizer): n/a
  - `<unnamed>` (EN08_Organization_CanonicalId): n/a

#### `TEST(InMemoryDocWriter, DW01_WriteDocument_ReturnsNonEmptyId)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:529
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemoryDocWriter): n/a
  - `<unnamed>` (DW01_WriteDocument_ReturnsNonEmptyId): n/a

#### `TEST(InMemoryDocWriter, DW02_DocumentCount_Increments)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:537
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemoryDocWriter): n/a
  - `<unnamed>` (DW02_DocumentCount_Increments): n/a

#### `TEST(InMemoryDocWriter, DW03_StoredDocument_ContainsSourceFileId)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:545
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemoryDocWriter): n/a
  - `<unnamed>` (DW03_StoredDocument_ContainsSourceFileId): n/a

#### `TEST(InMemoryGraphWriter, GW01_WriteEntities_StoredById)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:419
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemoryGraphWriter): n/a
  - `<unnamed>` (GW01_WriteEntities_StoredById): n/a

#### `TEST(InMemoryGraphWriter, GW02_WriteEntities_MergesPropertiesOnDuplicate)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:427
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemoryGraphWriter): n/a
  - `<unnamed>` (GW02_WriteEntities_MergesPropertiesOnDuplicate): n/a

#### `TEST(InMemoryGraphWriter, GW03_WriteRelations_StoredEdges)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:441
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemoryGraphWriter): n/a
  - `<unnamed>` (GW03_WriteRelations_StoredEdges): n/a

#### `TEST(InMemoryGraphWriter, GW04_NodeAndEdgeCount)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:449
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemoryGraphWriter): n/a
  - `<unnamed>` (GW04_NodeAndEdgeCount): n/a

#### `TEST(InMemoryGraphWriter, GW05_WriteEntitySet_CallsBoth)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:461
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemoryGraphWriter): n/a
  - `<unnamed>` (GW05_WriteEntitySet_CallsBoth): n/a

#### `TEST(InMemoryVectorWriter, VW01_WriteVectors_StoredByChunkId)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:489
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemoryVectorWriter): n/a
  - `<unnamed>` (VW01_WriteVectors_StoredByChunkId): n/a

#### `TEST(InMemoryVectorWriter, VW02_Overwrite_DuplicateChunkId)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:495
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemoryVectorWriter): n/a
  - `<unnamed>` (VW02_Overwrite_DuplicateChunkId): n/a

#### `TEST(InMemoryVectorWriter, VW03_VectorCount)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:505
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemoryVectorWriter): n/a
  - `<unnamed>` (VW03_VectorCount): n/a

#### `TEST(InMemoryVectorWriter, VW04_FindByChunkId_NotFound_ReturnsNullptr)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:512
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemoryVectorWriter): n/a
  - `<unnamed>` (VW04_FindByChunkId_NotFound_ReturnsNullptr): n/a

#### `TEST(InMemoryVectorWriter, VW05_FindByChunkId_Found_ReturnsRecord)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:517
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemoryVectorWriter): n/a
  - `<unnamed>` (VW05_FindByChunkId_Found_ReturnsRecord): n/a

#### `TEST(IngestionSinkBundle, SB01_WriteAll_CallsAllThreeSinks)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:558
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionSinkBundle): n/a
  - `<unnamed>` (SB01_WriteAll_CallsAllThreeSinks): n/a

#### `TEST(IngestionSinkBundle, SB02_NullSink_Skipped_NoError)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:577
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionSinkBundle): n/a
  - `<unnamed>` (SB02_NullSink_Skipped_NoError): n/a

#### `TEST(IngestionSinkBundle, SB03_EmptyChunks_NoVectorWrite)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:589
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionSinkBundle): n/a
  - `<unnamed>` (SB03_EmptyChunks_NoVectorWrite): n/a

#### `TEST(IngestionSinkBundle, SB04_GraphFailure_StillWritesLaterSinks)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:602
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionSinkBundle): n/a
  - `<unnamed>` (SB04_GraphFailure_StillWritesLaterSinks): n/a

#### `TEST(IngestionSinkBundle, SB05_VectorFailure_PreservesPriorAndWritesLaterSink)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:626
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionSinkBundle): n/a
  - `<unnamed>` (SB05_VectorFailure_PreservesPriorAndWritesLaterSink): n/a

#### `TEST(IngestionSinkBundle, SB06_DocumentFailure_PreservesPriorWrites)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:649
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionSinkBundle): n/a
  - `<unnamed>` (SB06_DocumentFailure_PreservesPriorWrites): n/a

#### `TEST(IngestionSinkBundle, SB07_MultipleFailures_AreAttemptedOnceAndAggregated)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:672
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionSinkBundle): n/a
  - `<unnamed>` (SB07_MultipleFailures_AreAttemptedOnceAndAggregated): n/a

#### `TEST(IngestionSinkBundle, SB08_NoApplicableSink_FailsSafely)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:692
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionSinkBundle): n/a
  - `<unnamed>` (SB08_NoApplicableSink_FailsSafely): n/a

#### `TEST(IngestionSinkBundle, SB09_AggregateFailureMessage_IsBounded)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:705
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionSinkBundle): n/a
  - `<unnamed>` (SB09_AggregateFailureMessage_IsBounded): n/a

#### `TEST(RelationBuilder, RB01_NormRefTarget_CITESEdge)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:279
- Brief: n/a
- Parameters:
  - `<unnamed>` (RelationBuilder): n/a
  - `<unnamed>` (RB01_NormRefTarget_CITESEdge): n/a

#### `TEST(RelationBuilder, RB02_RelationHintAmends_AMENDSEdge)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:297
- Brief: n/a
- Parameters:
  - `<unnamed>` (RelationBuilder): n/a
  - `<unnamed>` (RB02_RelationHintAmends_AMENDSEdge): n/a

#### `TEST(RelationBuilder, RB03_ParentSection_PARTOFEdge)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:314
- Brief: n/a
- Parameters:
  - `<unnamed>` (RelationBuilder): n/a
  - `<unnamed>` (RB03_ParentSection_PARTOFEdge): n/a

#### `TEST(RelationBuilder, RB04_CoOccurrence_SameSection_Edges)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:340
- Brief: n/a
- Parameters:
  - `<unnamed>` (RelationBuilder): n/a
  - `<unnamed>` (RB04_CoOccurrence_SameSection_Edges): n/a

#### `TEST(RelationBuilder, RB05_Idempotent_NoDuplicateEdges)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:375
- Brief: n/a
- Parameters:
  - `<unnamed>` (RelationBuilder): n/a
  - `<unnamed>` (RB05_Idempotent_NoDuplicateEdges): n/a

#### `TEST(RelationBuilder, RB06_IssuedBy_LegalDecision_Authority)`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:389
- Brief: n/a
- Parameters:
  - `<unnamed>` (RelationBuilder): n/a
  - `<unnamed>` (RB06_IssuedBy_LegalDecision_Authority): n/a

#### `ExtractionContext makeCtx(const std::string &file_id="sha256:test")`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:87
- Brief: n/a
- Parameters:
  - `file_id` (const std::string &): n/a

#### `BaseEntity makeEntity(EntityType et, const std::string &text, double conf=1.0, const std::string &id="")`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:76
- Brief: n/a
- Parameters:
  - `et` (EntityType): n/a
  - `text` (const std::string &): n/a
  - `conf` (double): n/a
  - `id` (const std::string &): n/a

#### `BaseEntitySet makeEntitySet(const std::string &file_id="sha256:test")`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:93
- Brief: n/a
- Parameters:
  - `file_id` (const std::string &): n/a

#### `VectorRecord makeVecRec(const std::string &chunk_id, const std::string &file_id="f1")`
- Source: `tests/ingestion/test_ingestion_assembler_sinks.cpp`:479
- Brief: n/a
- Parameters:
  - `chunk_id` (const std::string &): n/a
  - `file_id` (const std::string &): n/a

### test_ingestion_base_entity.cpp

#### `TEST(IngestionBaseEntity, BA01_DefaultEntityTypeUnknown)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:107
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBaseEntity): n/a
  - `<unnamed>` (BA01_DefaultEntityTypeUnknown): n/a

#### `TEST(IngestionBaseEntity, BA02_PropertyOrDefaultWhenAbsent)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:112
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBaseEntity): n/a
  - `<unnamed>` (BA02_PropertyOrDefaultWhenAbsent): n/a

#### `TEST(IngestionBaseEntity, BA03_PropertyOrReturnsValue)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:117
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBaseEntity): n/a
  - `<unnamed>` (BA03_PropertyOrReturnsValue): n/a

#### `TEST(IngestionBaseEntity, BA04_HasEmbedding)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:123
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBaseEntity): n/a
  - `<unnamed>` (BA04_HasEmbedding): n/a

#### `TEST(IngestionBaseEntity, BA05_DefaultRelationTypeUnknown)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:130
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBaseEntity): n/a
  - `<unnamed>` (BA05_DefaultRelationTypeUnknown): n/a

#### `TEST(IngestionBaseEntity, BA06_RelationFromToRoundtrip)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:135
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBaseEntity): n/a
  - `<unnamed>` (BA06_RelationFromToRoundtrip): n/a

#### `TEST(IngestionBaseEntity, BA07_VectorRecordRoundtrip)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:145
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBaseEntity): n/a
  - `<unnamed>` (BA07_VectorRecordRoundtrip): n/a

#### `TEST(IngestionBaseEntity, BA08_VectorRecordMetadata)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:156
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBaseEntity): n/a
  - `<unnamed>` (BA08_VectorRecordMetadata): n/a

#### `TEST(IngestionBaseEntity, BA09_BaseEntitySetDefaultQualityScore)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:164
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBaseEntity): n/a
  - `<unnamed>` (BA09_BaseEntitySetDefaultQualityScore): n/a

#### `TEST(IngestionBaseEntity, BA10_BaseEntitySetPopulated)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:169
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBaseEntity): n/a
  - `<unnamed>` (BA10_BaseEntitySetPopulated): n/a

#### `TEST(IngestionExtractionContext, EC01_DefaultAllFalse)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:51
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionExtractionContext): n/a
  - `<unnamed>` (EC01_DefaultAllFalse): n/a

#### `TEST(IngestionExtractionContext, EC02_HasTextAfterAssign)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:61
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionExtractionContext): n/a
  - `<unnamed>` (EC02_HasTextAfterAssign): n/a

#### `TEST(IngestionExtractionContext, EC03_HasChunksAfterAdd)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:67
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionExtractionContext): n/a
  - `<unnamed>` (EC03_HasChunksAfterAdd): n/a

#### `TEST(IngestionExtractionContext, EC04_HasEntitiesAfterAdd)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:75
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionExtractionContext): n/a
  - `<unnamed>` (EC04_HasEntitiesAfterAdd): n/a

#### `TEST(IngestionExtractionContext, EC05_HasEmbeddingsAfterAdd)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:81
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionExtractionContext): n/a
  - `<unnamed>` (EC05_HasEmbeddingsAfterAdd): n/a

#### `TEST(IngestionExtractionContext, EC06_HasGeoFeaturesAfterAdd)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:87
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionExtractionContext): n/a
  - `<unnamed>` (EC06_HasGeoFeaturesAfterAdd): n/a

#### `TEST(IngestionExtractionContext, EC07_ExtraOr)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:96
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionExtractionContext): n/a
  - `<unnamed>` (EC07_ExtraOr): n/a

#### `TEST(IngestionFileManifest, FM01_HasKnownFormat)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:25
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionFileManifest): n/a
  - `<unnamed>` (FM01_HasKnownFormat): n/a

#### `TEST(IngestionFileManifest, FM02_HasMime)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:32
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionFileManifest): n/a
  - `<unnamed>` (FM02_HasMime): n/a

#### `TEST(IngestionFileManifest, FM03_ExifOr)`
- Source: `tests/ingestion/test_ingestion_base_entity.cpp`:39
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionFileManifest): n/a
  - `<unnamed>` (FM03_ExifOr): n/a

### test_ingestion_builder.cpp

#### `TEST(IngestionBuilderApiSourceTest, CursorModeOptions)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:355
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderApiSourceTest): n/a
  - `<unnamed>` (CursorModeOptions): n/a

#### `TEST(IngestionBuilderApiSourceTest, IngestsViaManager)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:410
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderApiSourceTest): n/a
  - `<unnamed>` (IngestsViaManager): n/a

#### `TEST(IngestionBuilderApiSourceTest, MixedSourceTypes)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:388
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderApiSourceTest): n/a
  - `<unnamed>` (MixedSourceTypes): n/a

#### `TEST(IngestionBuilderApiSourceTest, OffsetModeOptions)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:339
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderApiSourceTest): n/a
  - `<unnamed>` (OffsetModeOptions): n/a

#### `TEST(IngestionBuilderApiSourceTest, PriorityPropagated)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:374
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderApiSourceTest): n/a
  - `<unnamed>` (PriorityPropagated): n/a

#### `TEST(IngestionBuilderApiSourceTest, RegistersApiSource)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:326
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderApiSourceTest): n/a
  - `<unnamed>` (RegistersApiSource): n/a

#### `TEST(IngestionBuilderTest, BuildsWithFilesystemSource)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:196
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderTest): n/a
  - `<unnamed>` (BuildsWithFilesystemSource): n/a

#### `TEST(IngestionBuilderTest, BuildsWithHuggingFaceSource)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:182
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderTest): n/a
  - `<unnamed>` (BuildsWithHuggingFaceSource): n/a

#### `TEST(IngestionBuilderTest, BuildsWithMultipleSources)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:211
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderTest): n/a
  - `<unnamed>` (BuildsWithMultipleSources): n/a

#### `TEST(IngestionBuilderTest, BuildsWithNoSources)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:176
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderTest): n/a
  - `<unnamed>` (BuildsWithNoSources): n/a

#### `TEST(IngestionBuilderTest, FullChain)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:272
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderTest): n/a
  - `<unnamed>` (FullChain): n/a

#### `TEST(IngestionBuilderTest, PriorityPropagated)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:306
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderTest): n/a
  - `<unnamed>` (PriorityPropagated): n/a

#### `TEST(IngestionBuilderTest, WithDryRun)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:263
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderTest): n/a
  - `<unnamed>` (WithDryRun): n/a

#### `TEST(IngestionBuilderTest, WithParallelProcessing)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:247
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderTest): n/a
  - `<unnamed>` (WithParallelProcessing): n/a

#### `TEST(IngestionBuilderTest, WithRateLimitConfig)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:235
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderTest): n/a
  - `<unnamed>` (WithRateLimitConfig): n/a

#### `TEST(IngestionBuilderTest, WithRetryConfig)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:222
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderTest): n/a
  - `<unnamed>` (WithRetryConfig): n/a

#### `TEST(IngestionBuilderTest, WithTargetCollection)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:255
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderTest): n/a
  - `<unnamed>` (WithTargetCollection): n/a

#### `TEST(IngestionManagerRateLimitTest, SetRateLimitDisabledNoThrow)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:104
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerRateLimitTest): n/a
  - `<unnamed>` (SetRateLimitDisabledNoThrow): n/a

#### `TEST(IngestionManagerRateLimitTest, SetRateLimitNoThrow)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:96
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerRateLimitTest): n/a
  - `<unnamed>` (SetRateLimitNoThrow): n/a

#### `TEST(IngestionMetricsExporterErrorCodeTest, ErrorCodeBreakdownEmitted)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:142
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionMetricsExporterErrorCodeTest): n/a
  - `<unnamed>` (ErrorCodeBreakdownEmitted): n/a

#### `TEST(IngestionMetricsExporterErrorCodeTest, NoBreakdownWhenNoErrors)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:162
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionMetricsExporterErrorCodeTest): n/a
  - `<unnamed>` (NoBreakdownWhenNoErrors): n/a

#### `TEST(IngestionMetricsExporterSourceTypeTest, FilesystemLabel)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:135
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionMetricsExporterSourceTypeTest): n/a
  - `<unnamed>` (FilesystemLabel): n/a

#### `TEST(IngestionMetricsExporterSourceTypeTest, WithSourceType)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:114
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionMetricsExporterSourceTypeTest): n/a
  - `<unnamed>` (WithSourceType): n/a

#### `TEST(IngestionMetricsExporterSourceTypeTest, WithoutSourceTypeOmitsLabel)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:125
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionMetricsExporterSourceTypeTest): n/a
  - `<unnamed>` (WithoutSourceTypeOmitsLabel): n/a

#### `TEST(IngestionStatsCorrelationIdTest, AssignedByManagerOnIngestSource)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:59
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionStatsCorrelationIdTest): n/a
  - `<unnamed>` (AssignedByManagerOnIngestSource): n/a

#### `TEST(IngestionStatsCorrelationIdTest, CanBeSetDirectly)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:53
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionStatsCorrelationIdTest): n/a
  - `<unnamed>` (CanBeSetDirectly): n/a

#### `TEST(IngestionStatsCorrelationIdTest, DefaultEmpty)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:47
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionStatsCorrelationIdTest): n/a
  - `<unnamed>` (DefaultEmpty): n/a

#### `TEST(IngestionStatsCorrelationIdTest, UniqueAcrossConsecutiveCalls)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:74
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionStatsCorrelationIdTest): n/a
  - `<unnamed>` (UniqueAcrossConsecutiveCalls): n/a

#### `TEST(RateLimitConfigTest, ConfigurableValues)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:32
- Brief: n/a
- Parameters:
  - `<unnamed>` (RateLimitConfigTest): n/a
  - `<unnamed>` (ConfigurableValues): n/a

#### `TEST(RateLimitConfigTest, DefaultDisabled)`
- Source: `tests/ingestion/test_ingestion_builder.cpp`:25
- Brief: n/a
- Parameters:
  - `<unnamed>` (RateLimitConfigTest): n/a
  - `<unnamed>` (DefaultDisabled): n/a

### test_ingestion_builtin_steps_v14.cpp

#### `TEST(ChunkEmbedStepTest, ING09_NameAndVersion)`
- Source: `tests/ingestion/test_ingestion_builtin_steps_v14.cpp`:168
- Brief: n/a
- Parameters:
  - `<unnamed>` (ChunkEmbedStepTest): n/a
  - `<unnamed>` (ING09_NameAndVersion): n/a

#### `TEST(ChunkEmbedStepTest, ING10_UnavailableBackendSkipped)`
- Source: `tests/ingestion/test_ingestion_builtin_steps_v14.cpp`:179
- Brief: n/a
- Parameters:
  - `<unnamed>` (ChunkEmbedStepTest): n/a
  - `<unnamed>` (ING10_UnavailableBackendSkipped): n/a

#### `TEST(ChunkEmbedStepTest, ING11_UnavailableBackendError)`
- Source: `tests/ingestion/test_ingestion_builtin_steps_v14.cpp`:201
- Brief: n/a
- Parameters:
  - `<unnamed>` (ChunkEmbedStepTest): n/a
  - `<unnamed>` (ING11_UnavailableBackendError): n/a

#### `TEST(ChunkEmbedStepTest, ING12_AvailableBackendProducesVectorRecords)`
- Source: `tests/ingestion/test_ingestion_builtin_steps_v14.cpp`:235
- Brief: n/a
- Parameters:
  - `<unnamed>` (ChunkEmbedStepTest): n/a
  - `<unnamed>` (ING12_AvailableBackendProducesVectorRecords): n/a

#### `TEST(DecompressStepTest, ING01_NameAndVersion)`
- Source: `tests/ingestion/test_ingestion_builtin_steps_v14.cpp`:45
- Brief: n/a
- Parameters:
  - `<unnamed>` (DecompressStepTest): n/a
  - `<unnamed>` (ING01_NameAndVersion): n/a

#### `TEST(DecompressStepTest, ING02_SupportedMimeTypes)`
- Source: `tests/ingestion/test_ingestion_builtin_steps_v14.cpp`:55
- Brief: n/a
- Parameters:
  - `<unnamed>` (DecompressStepTest): n/a
  - `<unnamed>` (ING02_SupportedMimeTypes): n/a

#### `TEST(DecompressStepTest, ING03_EmptyPathProducesWarning)`
- Source: `tests/ingestion/test_ingestion_builtin_steps_v14.cpp`:72
- Brief: n/a
- Parameters:
  - `<unnamed>` (DecompressStepTest): n/a
  - `<unnamed>` (ING03_EmptyPathProducesWarning): n/a

#### `TEST(DecompressStepTest, ING04_UnknownMimeTypeProducesWarning)`
- Source: `tests/ingestion/test_ingestion_builtin_steps_v14.cpp`:85
- Brief: n/a
- Parameters:
  - `<unnamed>` (DecompressStepTest): n/a
  - `<unnamed>` (ING04_UnknownMimeTypeProducesWarning): n/a

#### `TEST(LegalReferenceExtractorStepTest, ING05_NameAndVersion)`
- Source: `tests/ingestion/test_ingestion_builtin_steps_v14.cpp`:105
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalReferenceExtractorStepTest): n/a
  - `<unnamed>` (ING05_NameAndVersion): n/a

#### `TEST(LegalReferenceExtractorStepTest, ING06_EmptyTextSetsZeroCounts)`
- Source: `tests/ingestion/test_ingestion_builtin_steps_v14.cpp`:115
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalReferenceExtractorStepTest): n/a
  - `<unnamed>` (ING06_EmptyTextSetsZeroCounts): n/a

#### `TEST(LegalReferenceExtractorStepTest, ING07_ExtractsReferences)`
- Source: `tests/ingestion/test_ingestion_builtin_steps_v14.cpp`:130
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalReferenceExtractorStepTest): n/a
  - `<unnamed>` (ING07_ExtractsReferences): n/a

#### `TEST(LegalReferenceExtractorStepTest, ING08_DanglingRefProducesWarning)`
- Source: `tests/ingestion/test_ingestion_builtin_steps_v14.cpp`:149
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalReferenceExtractorStepTest): n/a
  - `<unnamed>` (ING08_DanglingRefProducesWarning): n/a

#### `StepConfig makeConfig(const nlohmann::json &cfg={})`
- Source: `tests/ingestion/test_ingestion_builtin_steps_v14.cpp`:36
- Brief: n/a
- Parameters:
  - `cfg` (const nlohmann::json &): n/a

#### `ExtractionContext makeCtx(const std::string &path="", const std::string &mime="")`
- Source: `tests/ingestion/test_ingestion_builtin_steps_v14.cpp`:27
- Brief: n/a
- Parameters:
  - `path` (const std::string &): n/a
  - `mime` (const std::string &): n/a

### test_ingestion_cdc.cpp

#### `TEST(CdcConnectorTest, AllOperationsProcessed)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:621
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (AllOperationsProcessed): n/a

#### `TEST(CdcConnectorTest, BuilderCustomPriority)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:573
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (BuilderCustomPriority): n/a

#### `TEST(CdcConnectorTest, BuilderDefaultPriority)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:564
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (BuilderDefaultPriority): n/a

#### `TEST(CdcConnectorTest, BuilderRegistersSource)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:545
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (BuilderRegistersSource): n/a

#### `TEST(CdcConnectorTest, DeleteEventUsesBeforeImage)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:247
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (DeleteEventUsesBeforeImage): n/a

#### `TEST(CdcConnectorTest, ElapsedSecondsPositive)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:645
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (ElapsedSecondsPositive): n/a

#### `TEST(CdcConnectorTest, EmptyBatchTerminates)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:460
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (EmptyBatchTerminates): n/a

#### `TEST(CdcConnectorTest, ExceptionInEventFetchIsHandled)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:504
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (ExceptionInEventFetchIsHandled): n/a

#### `TEST(CdcConnectorTest, GetDocumentCountAlwaysZero)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:171
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (GetDocumentCountAlwaysZero): n/a

#### `TEST(CdcConnectorTest, IngestMultipleBatches)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:223
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (IngestMultipleBatches): n/a

#### `TEST(CdcConnectorTest, IngestMultipleEventsInOneBatch)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:202
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (IngestMultipleEventsInOneBatch): n/a

#### `TEST(CdcConnectorTest, IngestSingleInsert)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:184
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (IngestSingleInsert): n/a

#### `TEST(CdcConnectorTest, InitializeMissingUrl)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:139
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (InitializeMissingUrl): n/a

#### `TEST(CdcConnectorTest, InitializeMySqlUrl)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:148
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (InitializeMySqlUrl): n/a

#### `TEST(CdcConnectorTest, InitializeValidConfig)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:117
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (InitializeValidConfig): n/a

#### `TEST(CdcConnectorTest, InitializeWithTableFilter)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:123
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (InitializeWithTableFilter): n/a

#### `TEST(CdcConnectorTest, InitializeWrongType)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:130
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (InitializeWrongType): n/a

#### `TEST(CdcConnectorTest, IsAvailableWithMock)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:158
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (IsAvailableWithMock): n/a

#### `TEST(CdcConnectorTest, MaxEventsLimit)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:436
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (MaxEventsLimit): n/a

#### `TEST(CdcConnectorTest, MetricsExporterHandlesCdcType)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:586
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (MetricsExporterHandlesCdcType): n/a

#### `TEST(CdcConnectorTest, MissingTextColumnFallsBackToJson)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:414
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (MissingTextColumnFallsBackToJson): n/a

#### `TEST(CdcConnectorTest, NoStreamWithoutMockReturnsNotSupported)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:524
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (NoStreamWithoutMockReturnsNotSupported): n/a

#### `TEST(CdcConnectorTest, NoTextColumnsUsesFullJson)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:397
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (NoTextColumnsUsesFullJson): n/a

#### `TEST(CdcConnectorTest, OperationsFilterIncludeDeleteOnly)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:355
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (OperationsFilterIncludeDeleteOnly): n/a

#### `TEST(CdcConnectorTest, OperationsFilterIncludeInsertOnly)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:335
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (OperationsFilterIncludeInsertOnly): n/a

#### `TEST(CdcConnectorTest, ProgressCallbackInvoked)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:476
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (ProgressCallbackInvoked): n/a

#### `TEST(CdcConnectorTest, RetryConfigPassthrough)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:608
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (RetryConfigPassthrough): n/a

#### `TEST(CdcConnectorTest, TableFilterAllowsMatchingTable)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:292
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (TableFilterAllowsMatchingTable): n/a

#### `TEST(CdcConnectorTest, TableFilterAllowsMultipleTables)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:311
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (TableFilterAllowsMultipleTables): n/a

#### `TEST(CdcConnectorTest, TextColumnsExtraction)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:379
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (TextColumnsExtraction): n/a

#### `TEST(CdcConnectorTest, UpdateEventUsesAfterImage)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:269
- Brief: n/a
- Parameters:
  - `<unnamed>` (CdcConnectorTest): n/a
  - `<unnamed>` (UpdateEventUsesAfterImage): n/a

#### `SourceConfig makeCdcConfig(const std::string &url="postgresql://localhost:5432/testdb", const std::string &slot_name="themis_cdc", const std::string &table_filter="", const std::string &text_cols="", const std::string &operations="")`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:46
- Brief: n/a
- Parameters:
  - `url` (const std::string &): n/a
  - `slot_name` (const std::string &): n/a
  - `table_filter` (const std::string &): n/a
  - `text_cols` (const std::string &): n/a
  - `operations` (const std::string &): n/a

#### `CdcConnector::CdcEvent makeDelete(const std::string &table, const std::string &key, std::unordered_map< std::string, std::string > before)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:83
- Brief: n/a
- Parameters:
  - `table` (const std::string &): n/a
  - `key` (const std::string &): n/a
  - `before` (std::unordered_map< std::string, std::string >): n/a

#### `CdcConnector::CdcEvent makeInsert(const std::string &table, const std::string &key, std::unordered_map< std::string, std::string > after)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:69
- Brief: n/a
- Parameters:
  - `table` (const std::string &): n/a
  - `key` (const std::string &): n/a
  - `after` (std::unordered_map< std::string, std::string >): n/a

#### `CdcConnector::CdcEvent makeUpdate(const std::string &table, const std::string &key, std::unordered_map< std::string, std::string > before, std::unordered_map< std::string, std::string > after)`
- Source: `tests/ingestion/test_ingestion_cdc.cpp`:97
- Brief: n/a
- Parameters:
  - `table` (const std::string &): n/a
  - `key` (const std::string &): n/a
  - `before` (std::unordered_map< std::string, std::string >): n/a
  - `after` (std::unordered_map< std::string, std::string >): n/a

### test_ingestion_checkpoint.cpp

#### `TEST(ApiConnectorCursorTest, CursorModeIngestsDocuments)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:462
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorCursorTest): n/a
  - `<unnamed>` (CursorModeIngestsDocuments): n/a

#### `TEST(ApiConnectorCursorTest, CursorModeStopsWhenNoCursorInResponse)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:483
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorCursorTest): n/a
  - `<unnamed>` (CursorModeStopsWhenNoCursorInResponse): n/a

#### `TEST(ApiConnectorCursorTest, CursorModeViaSetPaginationMode)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:504
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorCursorTest): n/a
  - `<unnamed>` (CursorModeViaSetPaginationMode): n/a

#### `TEST(ApiConnectorCursorTest, CursorModeWithProgressCallback)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:524
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorCursorTest): n/a
  - `<unnamed>` (CursorModeWithProgressCallback): n/a

#### `TEST(ApiConnectorCursorTest, InitializeWithCursorModeOption)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:438
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorCursorTest): n/a
  - `<unnamed>` (InitializeWithCursorModeOption): n/a

#### `TEST(ApiConnectorCursorTest, PaginationModeEnumValues)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:544
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorCursorTest): n/a
  - `<unnamed>` (PaginationModeEnumValues): n/a

#### `TEST(ApiConnectorCursorTest, SetCursorResponseFieldDoesNotCrash)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:457
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorCursorTest): n/a
  - `<unnamed>` (SetCursorResponseFieldDoesNotCrash): n/a

#### `TEST(ApiConnectorCursorTest, SetPaginationModeApiDoesNotCrash)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:451
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorCursorTest): n/a
  - `<unnamed>` (SetPaginationModeApiDoesNotCrash): n/a

#### `TEST(ApiConnectorTest, GetDocumentCountFromSimulatedResponse)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:287
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorTest): n/a
  - `<unnamed>` (GetDocumentCountFromSimulatedResponse): n/a

#### `TEST(ApiConnectorTest, IngestRespectMaxPages)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:320
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorTest): n/a
  - `<unnamed>` (IngestRespectMaxPages): n/a

#### `TEST(ApiConnectorTest, IngestReturnsDocumentsFromSimulatedPages)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:299
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorTest): n/a
  - `<unnamed>` (IngestReturnsDocumentsFromSimulatedPages): n/a

#### `TEST(ApiConnectorTest, IngestWithProgressCallback)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:353
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorTest): n/a
  - `<unnamed>` (IngestWithProgressCallback): n/a

#### `TEST(ApiConnectorTest, InitializeFailsForNonApiType)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:260
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorTest): n/a
  - `<unnamed>` (InitializeFailsForNonApiType): n/a

#### `TEST(ApiConnectorTest, InitializeWithApiType)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:251
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorTest): n/a
  - `<unnamed>` (InitializeWithApiType): n/a

#### `TEST(ApiConnectorTest, IsAvailableAfterValidInit)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:269
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorTest): n/a
  - `<unnamed>` (IsAvailableAfterValidInit): n/a

#### `TEST(ApiConnectorTest, IsAvailableReturnsFalseWithoutEndpoint)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:281
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorTest): n/a
  - `<unnamed>` (IsAvailableReturnsFalseWithoutEndpoint): n/a

#### `TEST(ApiConnectorTest, SetApiKeyDoesNotCrash)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:336
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorTest): n/a
  - `<unnamed>` (SetApiKeyDoesNotCrash): n/a

#### `TEST(ApiConnectorTest, SetPageSizeDoesNotCrash)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:341
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorTest): n/a
  - `<unnamed>` (SetPageSizeDoesNotCrash): n/a

#### `TEST(ApiConnectorTest, SetRetryConfigDoesNotCrash)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:346
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorTest): n/a
  - `<unnamed>` (SetRetryConfigDoesNotCrash): n/a

#### `TEST(IngestionManagerApiTest, CursorModeViaSourceConfigOptions)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:411
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerApiTest): n/a
  - `<unnamed>` (CursorModeViaSourceConfigOptions): n/a

#### `TEST(IngestionManagerApiTest, DatabaseSourceStillUnsupported)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:389
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerApiTest): n/a
  - `<unnamed>` (DatabaseSourceStillUnsupported): n/a

#### `TEST(IngestionManagerApiTest, RegisterAndIngestApiSource)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:373
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerApiTest): n/a
  - `<unnamed>` (RegisterAndIngestApiSource): n/a

#### `TEST_F(CheckpointTest, CheckpointWrittenAfterSuccessfulIngestSource)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:203
- Brief: n/a
- Parameters:
  - `<unnamed>` (CheckpointTest): n/a
  - `<unnamed>` (CheckpointWrittenAfterSuccessfulIngestSource): n/a

#### `TEST_F(CheckpointTest, ClearCheckpointReturnsFalseWhenNoneSet)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:185
- Brief: n/a
- Parameters:
  - `<unnamed>` (CheckpointTest): n/a
  - `<unnamed>` (ClearCheckpointReturnsFalseWhenNoneSet): n/a

#### `TEST_F(CheckpointTest, ClearCheckpointViaManager)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:230
- Brief: n/a
- Parameters:
  - `<unnamed>` (CheckpointTest): n/a
  - `<unnamed>` (ClearCheckpointViaManager): n/a

#### `TEST_F(CheckpointTest, ClearNonExistentReturnsFalse)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:101
- Brief: n/a
- Parameters:
  - `<unnamed>` (CheckpointTest): n/a
  - `<unnamed>` (ClearNonExistentReturnsFalse): n/a

#### `TEST_F(CheckpointTest, ClearRemovesFile)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:89
- Brief: n/a
- Parameters:
  - `<unnamed>` (CheckpointTest): n/a
  - `<unnamed>` (ClearRemovesFile): n/a

#### `TEST_F(CheckpointTest, CorruptFileReturnsFalse)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:155
- Brief: n/a
- Parameters:
  - `<unnamed>` (CheckpointTest): n/a
  - `<unnamed>` (CorruptFileReturnsFalse): n/a

#### `TEST_F(CheckpointTest, EmptyCursorRoundtrips)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:143
- Brief: n/a
- Parameters:
  - `<unnamed>` (CheckpointTest): n/a
  - `<unnamed>` (EmptyCursorRoundtrips): n/a

#### `TEST_F(CheckpointTest, ExistsAfterWrite)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:78
- Brief: n/a
- Parameters:
  - `<unnamed>` (CheckpointTest): n/a
  - `<unnamed>` (ExistsAfterWrite): n/a

#### `TEST_F(CheckpointTest, GetCheckpointReturnsFalseWhenNoneSet)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:178
- Brief: n/a
- Parameters:
  - `<unnamed>` (CheckpointTest): n/a
  - `<unnamed>` (GetCheckpointReturnsFalseWhenNoneSet): n/a

#### `TEST_F(CheckpointTest, IncrementalModeDefaultOff)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:190
- Brief: n/a
- Parameters:
  - `<unnamed>` (CheckpointTest): n/a
  - `<unnamed>` (IncrementalModeDefaultOff): n/a

#### `TEST_F(CheckpointTest, IncrementalModeToggle)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:195
- Brief: n/a
- Parameters:
  - `<unnamed>` (CheckpointTest): n/a
  - `<unnamed>` (IncrementalModeToggle): n/a

#### `TEST_F(CheckpointTest, OverwriteUpdatesValues)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:112
- Brief: n/a
- Parameters:
  - `<unnamed>` (CheckpointTest): n/a
  - `<unnamed>` (OverwriteUpdatesValues): n/a

#### `TEST_F(CheckpointTest, ReadNonExistentReturnsFalse)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:106
- Brief: n/a
- Parameters:
  - `<unnamed>` (CheckpointTest): n/a
  - `<unnamed>` (ReadNonExistentReturnsFalse): n/a

#### `TEST_F(CheckpointTest, SetCheckpointDirDoesNotCrash)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:172
- Brief: n/a
- Parameters:
  - `<unnamed>` (CheckpointTest): n/a
  - `<unnamed>` (SetCheckpointDirDoesNotCrash): n/a

#### `TEST_F(CheckpointTest, SourceIdWithSpecialCharsIsSanitised)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:130
- Brief: n/a
- Parameters:
  - `<unnamed>` (CheckpointTest): n/a
  - `<unnamed>` (SourceIdWithSpecialCharsIsSanitised): n/a

#### `TEST_F(CheckpointTest, WriteAndRead)`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:56
- Brief: n/a
- Parameters:
  - `<unnamed>` (CheckpointTest): n/a
  - `<unnamed>` (WriteAndRead): n/a

#### `ApiHttpGetFn makeMockHttpGet()`
- Source: `tests/ingestion/test_ingestion_checkpoint.cpp`:23
- Brief: n/a
- Parameters: none

### test_ingestion_contract_hardening_focused.cpp

#### `TEST(IngestionContractHardeningINCH01, AckImpliesDurability)`
- Source: `tests/ingestion/test_ingestion_contract_hardening_focused.cpp`:156
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionContractHardeningINCH01): n/a
  - `<unnamed>` (AckImpliesDurability): n/a

#### `TEST(IngestionContractHardeningINCH02, BufferFullSignalNotSilentBlock)`
- Source: `tests/ingestion/test_ingestion_contract_hardening_focused.cpp`:171
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionContractHardeningINCH02): n/a
  - `<unnamed>` (BufferFullSignalNotSilentBlock): n/a

#### `TEST(IngestionContractHardeningINCH03, BufferFullIsBackOff)`
- Source: `tests/ingestion/test_ingestion_contract_hardening_focused.cpp`:185
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionContractHardeningINCH03): n/a
  - `<unnamed>` (BufferFullIsBackOff): n/a

#### `TEST(IngestionContractHardeningINCH04, BackPressureSignalDeadlineContract)`
- Source: `tests/ingestion/test_ingestion_contract_hardening_focused.cpp`:194
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionContractHardeningINCH04): n/a
  - `<unnamed>` (BackPressureSignalDeadlineContract): n/a

#### `TEST(IngestionContractHardeningINCH05, PartialBatchNotVisiblePreCommit)`
- Source: `tests/ingestion/test_ingestion_contract_hardening_focused.cpp`:215
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionContractHardeningINCH05): n/a
  - `<unnamed>` (PartialBatchNotVisiblePreCommit): n/a

#### `TEST(IngestionContractHardeningINCH06, BatchCommitPreservesOrdering)`
- Source: `tests/ingestion/test_ingestion_contract_hardening_focused.cpp`:230
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionContractHardeningINCH06): n/a
  - `<unnamed>` (BatchCommitPreservesOrdering): n/a

#### `TEST(IngestionContractHardeningINCH07, RollbackNoRowsVisible)`
- Source: `tests/ingestion/test_ingestion_contract_hardening_focused.cpp`:247
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionContractHardeningINCH07): n/a
  - `<unnamed>` (RollbackNoRowsVisible): n/a

#### `TEST(IngestionContractHardeningINCH08, BatchSizeLimitEnforced)`
- Source: `tests/ingestion/test_ingestion_contract_hardening_focused.cpp`:261
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionContractHardeningINCH08): n/a
  - `<unnamed>` (BatchSizeLimitEnforced): n/a

#### `TEST(IngestionContractHardeningINCH09, ValidSchemaAccepted)`
- Source: `tests/ingestion/test_ingestion_contract_hardening_focused.cpp`:282
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionContractHardeningINCH09): n/a
  - `<unnamed>` (ValidSchemaAccepted): n/a

#### `TEST(IngestionContractHardeningINCH10, InvalidSchemaRejectedBeforeAck)`
- Source: `tests/ingestion/test_ingestion_contract_hardening_focused.cpp`:295
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionContractHardeningINCH10): n/a
  - `<unnamed>` (InvalidSchemaRejectedBeforeAck): n/a

#### `TEST(IngestionContractHardeningINCH11, SchemaValidationBeforeDataWrite)`
- Source: `tests/ingestion/test_ingestion_contract_hardening_focused.cpp`:309
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionContractHardeningINCH11): n/a
  - `<unnamed>` (SchemaValidationBeforeDataWrite): n/a

#### `TEST(IngestionContractHardeningINCH12, SchemaInvalidIsPermanentRejection)`
- Source: `tests/ingestion/test_ingestion_contract_hardening_focused.cpp`:324
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionContractHardeningINCH12): n/a
  - `<unnamed>` (SchemaInvalidIsPermanentRejection): n/a

#### `TEST(IngestionContractHardeningINCH13, BackPressureExplicitSignal)`
- Source: `tests/ingestion/test_ingestion_contract_hardening_focused.cpp`:333
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionContractHardeningINCH13): n/a
  - `<unnamed>` (BackPressureExplicitSignal): n/a

#### `TEST(IngestionContractHardeningINCH14, QuotaExceededSurfaced)`
- Source: `tests/ingestion/test_ingestion_contract_hardening_focused.cpp`:348
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionContractHardeningINCH14): n/a
  - `<unnamed>` (QuotaExceededSurfaced): n/a

#### `TEST(IngestionContractHardeningINCH15, QuotaExceededIsBackOff)`
- Source: `tests/ingestion/test_ingestion_contract_hardening_focused.cpp`:359
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionContractHardeningINCH15): n/a
  - `<unnamed>` (QuotaExceededIsBackOff): n/a

#### `TEST(IngestionContractHardeningINCH16, StrongAckDurabilityLevels)`
- Source: `tests/ingestion/test_ingestion_contract_hardening_focused.cpp`:368
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionContractHardeningINCH16): n/a
  - `<unnamed>` (StrongAckDurabilityLevels): n/a

#### `TEST(IngestionContractHardeningRetryContract, CanonicalRetryMappings)`
- Source: `tests/ingestion/test_ingestion_contract_hardening_focused.cpp`:377
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionContractHardeningRetryContract): n/a
  - `<unnamed>` (CanonicalRetryMappings): n/a

### test_ingestion_coordinator.cpp

#### `TEST(ConsistentHashRingTest, AddNodeIsIdempotent)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:211
- Brief: n/a
- Parameters:
  - `<unnamed>` (ConsistentHashRingTest): n/a
  - `<unnamed>` (AddNodeIsIdempotent): n/a

#### `TEST(ConsistentHashRingTest, DistributionAcrossMultipleNodes)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:250
- Brief: n/a
- Parameters:
  - `<unnamed>` (ConsistentHashRingTest): n/a
  - `<unnamed>` (DistributionAcrossMultipleNodes): n/a

#### `TEST(ConsistentHashRingTest, EmptyRingReturnsEmpty)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:196
- Brief: n/a
- Parameters:
  - `<unnamed>` (ConsistentHashRingTest): n/a
  - `<unnamed>` (EmptyRingReturnsEmpty): n/a

#### `TEST(ConsistentHashRingTest, KeyMappingIsConsistentAfterAddRemove)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:235
- Brief: n/a
- Parameters:
  - `<unnamed>` (ConsistentHashRingTest): n/a
  - `<unnamed>` (KeyMappingIsConsistentAfterAddRemove): n/a

#### `TEST(ConsistentHashRingTest, RemoveNodeRestoresSingleOwner)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:218
- Brief: n/a
- Parameters:
  - `<unnamed>` (ConsistentHashRingTest): n/a
  - `<unnamed>` (RemoveNodeRestoresSingleOwner): n/a

#### `TEST(ConsistentHashRingTest, RemoveNonExistentNodeIsNoOp)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:228
- Brief: n/a
- Parameters:
  - `<unnamed>` (ConsistentHashRingTest): n/a
  - `<unnamed>` (RemoveNonExistentNodeIsNoOp): n/a

#### `TEST(ConsistentHashRingTest, SingleNodeOwnsAllKeys)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:202
- Brief: n/a
- Parameters:
  - `<unnamed>` (ConsistentHashRingTest): n/a
  - `<unnamed>` (SingleNodeOwnsAllKeys): n/a

#### `TEST(InMemorySharedCheckpointStoreTest, ClearNonExistentReturnsFalse)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:935
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemorySharedCheckpointStoreTest): n/a
  - `<unnamed>` (ClearNonExistentReturnsFalse): n/a

#### `TEST(InMemorySharedCheckpointStoreTest, ClearRemovesEntry)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:923
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemorySharedCheckpointStoreTest): n/a
  - `<unnamed>` (ClearRemovesEntry): n/a

#### `TEST(InMemorySharedCheckpointStoreTest, ExistsReturnsTrueAfterWrite)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:912
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemorySharedCheckpointStoreTest): n/a
  - `<unnamed>` (ExistsReturnsTrueAfterWrite): n/a

#### `TEST(InMemorySharedCheckpointStoreTest, OverwriteUpdatesValue)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:940
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemorySharedCheckpointStoreTest): n/a
  - `<unnamed>` (OverwriteUpdatesValue): n/a

#### `TEST(InMemorySharedCheckpointStoreTest, ReadMissingReturnsFalse)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:906
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemorySharedCheckpointStoreTest): n/a
  - `<unnamed>` (ReadMissingReturnsFalse): n/a

#### `TEST(InMemorySharedCheckpointStoreTest, SizeReflectsEntryCount)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:958
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemorySharedCheckpointStoreTest): n/a
  - `<unnamed>` (SizeReflectsEntryCount): n/a

#### `TEST(InMemorySharedCheckpointStoreTest, ThreadSafeConcurrentWrites)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:973
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemorySharedCheckpointStoreTest): n/a
  - `<unnamed>` (ThreadSafeConcurrentWrites): n/a

#### `TEST(InMemorySharedCheckpointStoreTest, WriteAndRead)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:892
- Brief: n/a
- Parameters:
  - `<unnamed>` (InMemorySharedCheckpointStoreTest): n/a
  - `<unnamed>` (WriteAndRead): n/a

#### `TEST(InProcessLeaderElectionTest, EpochIncrementsOnOwnerChange)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:181
- Brief: n/a
- Parameters:
  - `<unnamed>` (InProcessLeaderElectionTest): n/a
  - `<unnamed>` (EpochIncrementsOnOwnerChange): n/a

#### `TEST(InProcessLeaderElectionTest, ExpiredLeaseAllowsNewOwner)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:168
- Brief: n/a
- Parameters:
  - `<unnamed>` (InProcessLeaderElectionTest): n/a
  - `<unnamed>` (ExpiredLeaseAllowsNewOwner): n/a

#### `TEST(InProcessLeaderElectionTest, FirstNodeAcquires)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:121
- Brief: n/a
- Parameters:
  - `<unnamed>` (InProcessLeaderElectionTest): n/a
  - `<unnamed>` (FirstNodeAcquires): n/a

#### `TEST(InProcessLeaderElectionTest, RenewalByOwner)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:137
- Brief: n/a
- Parameters:
  - `<unnamed>` (InProcessLeaderElectionTest): n/a
  - `<unnamed>` (RenewalByOwner): n/a

#### `TEST(InProcessLeaderElectionTest, RevokeByNonOwnerIsNoOp)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:159
- Brief: n/a
- Parameters:
  - `<unnamed>` (InProcessLeaderElectionTest): n/a
  - `<unnamed>` (RevokeByNonOwnerIsNoOp): n/a

#### `TEST(InProcessLeaderElectionTest, RevokeReleasesLease)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:148
- Brief: n/a
- Parameters:
  - `<unnamed>` (InProcessLeaderElectionTest): n/a
  - `<unnamed>` (RevokeReleasesLease): n/a

#### `TEST(InProcessLeaderElectionTest, SecondNodeCannotAcquireWhileLeaseValid)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:129
- Brief: n/a
- Parameters:
  - `<unnamed>` (InProcessLeaderElectionTest): n/a
  - `<unnamed>` (SecondNodeCannotAcquireWhileLeaseValid): n/a

#### `TEST(InProcessWorkerNodeTest, EmptySourcesFastPath)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:281
- Brief: n/a
- Parameters:
  - `<unnamed>` (InProcessWorkerNodeTest): n/a
  - `<unnamed>` (EmptySourcesFastPath): n/a

#### `TEST(InProcessWorkerNodeTest, InitiallyAvailable)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:276
- Brief: n/a
- Parameters:
  - `<unnamed>` (InProcessWorkerNodeTest): n/a
  - `<unnamed>` (InitiallyAvailable): n/a

#### `TEST(InProcessWorkerNodeTest, NodeIdIsPreserved)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:289
- Brief: n/a
- Parameters:
  - `<unnamed>` (InProcessWorkerNodeTest): n/a
  - `<unnamed>` (NodeIdIsPreserved): n/a

#### `TEST(IngestionCoordinatorAggregateTest, PartialReportsAggregated)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:613
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorAggregateTest): n/a
  - `<unnamed>` (PartialReportsAggregated): n/a

#### `TEST(IngestionCoordinatorCallbackTest, ProgressCallbackInvoked)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:648
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorCallbackTest): n/a
  - `<unnamed>` (ProgressCallbackInvoked): n/a

#### `TEST(IngestionCoordinatorCheckpointStoreTest, CheckpointWrittenAfterIngest)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:1047
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorCheckpointStoreTest): n/a
  - `<unnamed>` (CheckpointWrittenAfterIngest): n/a

#### `TEST(IngestionCoordinatorCheckpointStoreTest, CheckpointWrittenForZeroDocSource)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:1074
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorCheckpointStoreTest): n/a
  - `<unnamed>` (CheckpointWrittenForZeroDocSource): n/a

#### `TEST(IngestionCoordinatorCheckpointStoreTest, DefaultStoreIsInMemory)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:1001
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorCheckpointStoreTest): n/a
  - `<unnamed>` (DefaultStoreIsInMemory): n/a

#### `TEST(IngestionCoordinatorCheckpointStoreTest, InjectedStoreIsUsed)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:1017
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorCheckpointStoreTest): n/a
  - `<unnamed>` (InjectedStoreIsUsed): n/a

#### `TEST(IngestionCoordinatorCheckpointStoreTest, SetStoreWhileRunningThrows)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:1030
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorCheckpointStoreTest): n/a
  - `<unnamed>` (SetStoreWhileRunningThrows): n/a

#### `TEST(IngestionCoordinatorErrorKeyTest, WorkerTimeoutErrorCodeIsNotRetryable)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:700
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorErrorKeyTest): n/a
  - `<unnamed>` (WorkerTimeoutErrorCodeIsNotRetryable): n/a

#### `TEST(IngestionCoordinatorIngestTest, IngestAllNoSources)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:469
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorIngestTest): n/a
  - `<unnamed>` (IngestAllNoSources): n/a

#### `TEST(IngestionCoordinatorIngestTest, IngestAllWithMockNodes)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:483
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorIngestTest): n/a
  - `<unnamed>` (IngestAllWithMockNodes): n/a

#### `TEST(IngestionCoordinatorIngestTest, LeaderAcquisitionFailureReturnsErrorReport)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:514
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorIngestTest): n/a
  - `<unnamed>` (LeaderAcquisitionFailureReturnsErrorReport): n/a

#### `TEST(IngestionCoordinatorLeaderTest, LeaderIdSetAfterIngest)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:560
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorLeaderTest): n/a
  - `<unnamed>` (LeaderIdSetAfterIngest): n/a

#### `TEST(IngestionCoordinatorLeaderTest, NoLeaderBeforeFirstIngest)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:544
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorLeaderTest): n/a
  - `<unnamed>` (NoLeaderBeforeFirstIngest): n/a

#### `TEST(IngestionCoordinatorLifecycleTest, DefaultConstruction)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:298
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorLifecycleTest): n/a
  - `<unnamed>` (DefaultConstruction): n/a

#### `TEST(IngestionCoordinatorLifecycleTest, StartAndStop)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:303
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorLifecycleTest): n/a
  - `<unnamed>` (StartAndStop): n/a

#### `TEST(IngestionCoordinatorLifecycleTest, StartIsIdempotent)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:316
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorLifecycleTest): n/a
  - `<unnamed>` (StartIsIdempotent): n/a

#### `TEST(IngestionCoordinatorLifecycleTest, StopWithoutStartIsNoOp)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:328
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorLifecycleTest): n/a
  - `<unnamed>` (StopWithoutStartIsNoOp): n/a

#### `TEST(IngestionCoordinatorMetricsTest, InitialMetrics)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:583
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorMetricsTest): n/a
  - `<unnamed>` (InitialMetrics): n/a

#### `TEST(IngestionCoordinatorMetricsTest, MetricsUpdatedAfterIngest)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:590
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorMetricsTest): n/a
  - `<unnamed>` (MetricsUpdatedAfterIngest): n/a

#### `TEST(IngestionCoordinatorNodesTest, DefaultNodesCreatedOnStart)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:338
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorNodesTest): n/a
  - `<unnamed>` (DefaultNodesCreatedOnStart): n/a

#### `TEST(IngestionCoordinatorNodesTest, DuplicateNodeRegistrationIgnored)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:376
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorNodesTest): n/a
  - `<unnamed>` (DuplicateNodeRegistrationIgnored): n/a

#### `TEST(IngestionCoordinatorNodesTest, RegisterExternalNode)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:351
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorNodesTest): n/a
  - `<unnamed>` (RegisterExternalNode): n/a

#### `TEST(IngestionCoordinatorNodesTest, RegisterNullptrIsNoOp)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:369
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorNodesTest): n/a
  - `<unnamed>` (RegisterNullptrIsNoOp): n/a

#### `TEST(IngestionCoordinatorPartitionTest, AllSourcesAssigned)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:414
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorPartitionTest): n/a
  - `<unnamed>` (AllSourcesAssigned): n/a

#### `TEST(IngestionCoordinatorPartitionTest, EmptySourcesReturnEmptyPartitions)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:395
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorPartitionTest): n/a
  - `<unnamed>` (EmptySourcesReturnEmptyPartitions): n/a

#### `TEST(IngestionCoordinatorPartitionTest, PartitioningIsDeterministic)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:439
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorPartitionTest): n/a
  - `<unnamed>` (PartitioningIsDeterministic): n/a

#### `TEST(IngestionCoordinatorPerfTest, CoordinatorOverheadAtMost5Percent)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:1216
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorPerfTest): n/a
  - `<unnamed>` (CoordinatorOverheadAtMost5Percent): n/a

#### `TEST(IngestionCoordinatorPerfTest, LinearScaling4WorkersVs1Worker)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:1108
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorPerfTest): n/a
  - `<unnamed>` (LinearScaling4WorkersVs1Worker): n/a

#### `TEST(IngestionCoordinatorShutdownTest, StopReturnsQuickly)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:674
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorShutdownTest): n/a
  - `<unnamed>` (StopReturnsQuickly): n/a

#### `TEST(IngestionCoordinatorWorkStealingTest, UnbalancedLoadIsProcessedCorrectly)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:855
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionCoordinatorWorkStealingTest): n/a
  - `<unnamed>` (UnbalancedLoadIsProcessedCorrectly): n/a

#### `TEST(WorkStealingPoolTest, EmptyPoolReturnsEmpty)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:744
- Brief: n/a
- Parameters:
  - `<unnamed>` (WorkStealingPoolTest): n/a
  - `<unnamed>` (EmptyPoolReturnsEmpty): n/a

#### `TEST(WorkStealingPoolTest, IdleWorkerStealsFromBusyWorker)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:772
- Brief: n/a
- Parameters:
  - `<unnamed>` (WorkStealingPoolTest): n/a
  - `<unnamed>` (IdleWorkerStealsFromBusyWorker): n/a

#### `TEST(WorkStealingPoolTest, MultipleWorkersBalanceLoad)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:806
- Brief: n/a
- Parameters:
  - `<unnamed>` (WorkStealingPoolTest): n/a
  - `<unnamed>` (MultipleWorkersBalanceLoad): n/a

#### `TEST(WorkStealingPoolTest, NodeCountReflectsWorkers)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:829
- Brief: n/a
- Parameters:
  - `<unnamed>` (WorkStealingPoolTest): n/a
  - `<unnamed>` (NodeCountReflectsWorkers): n/a

#### `TEST(WorkStealingPoolTest, PendingCountDecreasesAfterRun)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:838
- Brief: n/a
- Parameters:
  - `<unnamed>` (WorkStealingPoolTest): n/a
  - `<unnamed>` (PendingCountDecreasesAfterRun): n/a

#### `TEST(WorkStealingPoolTest, SingleWorkerProcessesAllSources)`
- Source: `tests/ingestion/test_ingestion_coordinator.cpp`:753
- Brief: n/a
- Parameters:
  - `<unnamed>` (WorkStealingPoolTest): n/a
  - `<unnamed>` (SingleWorkerProcessesAllSources): n/a

### test_ingestion_database.cpp

#### `TEST(DatabaseConnectorTest, BuilderCustomPriority)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:404
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (BuilderCustomPriority): n/a

#### `TEST(DatabaseConnectorTest, BuilderDefaultPriority)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:393
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (BuilderDefaultPriority): n/a

#### `TEST(DatabaseConnectorTest, BuilderRegistersSource)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:374
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (BuilderRegistersSource): n/a

#### `TEST(DatabaseConnectorTest, CredentialsAbsentFromErrors)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:482
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (CredentialsAbsentFromErrors): n/a

#### `TEST(DatabaseConnectorTest, EmptyBatchTerminates)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:285
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (EmptyBatchTerminates): n/a

#### `TEST(DatabaseConnectorTest, EmptyTextColumnFallsBackToJson)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:236
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (EmptyTextColumnFallsBackToJson): n/a

#### `TEST(DatabaseConnectorTest, ExceptionInRowFetchIsHandled)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:331
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (ExceptionInRowFetchIsHandled): n/a

#### `TEST(DatabaseConnectorTest, GetDocumentCountWithMockReturnsZero)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:136
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (GetDocumentCountWithMockReturnsZero): n/a

#### `TEST(DatabaseConnectorTest, IngestMultipleRows)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:170
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (IngestMultipleRows): n/a

#### `TEST(DatabaseConnectorTest, IngestSingleRow)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:150
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (IngestSingleRow): n/a

#### `TEST(DatabaseConnectorTest, InitializeMissingTableAndQuery)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:94
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (InitializeMissingTableAndQuery): n/a

#### `TEST(DatabaseConnectorTest, InitializeSqlServerUrl)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:110
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (InitializeSqlServerUrl): n/a

#### `TEST(DatabaseConnectorTest, InitializeSqliteUrl)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:104
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (InitializeSqliteUrl): n/a

#### `TEST(DatabaseConnectorTest, InitializeValidConfig)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:71
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (InitializeValidConfig): n/a

#### `TEST(DatabaseConnectorTest, InitializeWithQuery)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:77
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (InitializeWithQuery): n/a

#### `TEST(DatabaseConnectorTest, InitializeWrongType)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:85
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (InitializeWrongType): n/a

#### `TEST(DatabaseConnectorTest, IsAvailableWithMock)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:122
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (IsAvailableWithMock): n/a

#### `TEST(DatabaseConnectorTest, MaxRowsLimit)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:260
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (MaxRowsLimit): n/a

#### `TEST(DatabaseConnectorTest, MetricsExporterHandlesDatabaseType)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:420
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (MetricsExporterHandlesDatabaseType): n/a

#### `TEST(DatabaseConnectorTest, MinimalJdbcUrlWithTable)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:472
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (MinimalJdbcUrlWithTable): n/a

#### `TEST(DatabaseConnectorTest, MySqlJdbcUrlInitializes)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:457
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (MySqlJdbcUrlInitializes): n/a

#### `TEST(DatabaseConnectorTest, NoOdbcWithoutMockReturnsNotSupported)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:352
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (NoOdbcWithoutMockReturnsNotSupported): n/a

#### `TEST(DatabaseConnectorTest, NoTextColumnsUsesJsonFallback)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:217
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (NoTextColumnsUsesJsonFallback): n/a

#### `TEST(DatabaseConnectorTest, ProgressCallbackInvoked)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:302
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (ProgressCallbackInvoked): n/a

#### `TEST(DatabaseConnectorTest, RetryConfigPassthrough)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:443
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (RetryConfigPassthrough): n/a

#### `TEST(DatabaseConnectorTest, SqlServerJdbcUrlInitializes)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:464
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (SqlServerJdbcUrlInitializes): n/a

#### `TEST(DatabaseConnectorTest, TextColumnExtraction)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:197
- Brief: n/a
- Parameters:
  - `<unnamed>` (DatabaseConnectorTest): n/a
  - `<unnamed>` (TextColumnExtraction): n/a

#### `SourceConfig makeDbConfig(const std::string &jdbc_url="jdbc:postgresql://localhost:5432/testdb", const std::string &table="documents", const std::string &query="", const std::string &text_cols="")`
- Source: `tests/ingestion/test_ingestion_database.cpp`:37
- Brief: n/a
- Parameters:
  - `jdbc_url` (const std::string &): n/a
  - `table` (const std::string &): n/a
  - `query` (const std::string &): n/a
  - `text_cols` (const std::string &): n/a

#### `DatabaseConnector::DbRow makeRow(std::initializer_list< std::pair< std::string, std::string > > cols)`
- Source: `tests/ingestion/test_ingestion_database.cpp`:58
- Brief: n/a
- Parameters:
  - `cols` (std::initializer_list< std::pair< std::string, std::string > >): n/a

### test_ingestion_error_contract_focused.cpp

#### `GTEST_ALLOW_UNINSTANTIATED_PARAMETERIZED_TEST(ErrorContractPhase3)`
- Source: `tests/ingestion/test_ingestion_error_contract_focused.cpp`:467
- Brief: n/a
- Parameters:
  - `<unnamed>` (ErrorContractPhase3): n/a

### test_ingestion_errors.cpp

#### `TEST(FileSystemIngesterErrorsTest, IngestMissingPathHasFatalError)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:282
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIngesterErrorsTest): n/a
  - `<unnamed>` (IngestMissingPathHasFatalError): n/a

#### `TEST(FileSystemIngesterErrorsTest, IngestTextFile)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:301
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIngesterErrorsTest): n/a
  - `<unnamed>` (IngestTextFile): n/a

#### `TEST(FileSystemIngesterErrorsTest, MissingPathReturnsError)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:270
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIngesterErrorsTest): n/a
  - `<unnamed>` (MissingPathReturnsError): n/a

#### `TEST(IngestionErrorTest, FatalError)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:35
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionErrorTest): n/a
  - `<unnamed>` (FatalError): n/a

#### `TEST(IngestionErrorTest, NotRetryableOnNotFound)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:74
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionErrorTest): n/a
  - `<unnamed>` (NotRetryableOnNotFound): n/a

#### `TEST(IngestionErrorTest, NotRetryableOnUnauthorized)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:81
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionErrorTest): n/a
  - `<unnamed>` (NotRetryableOnUnauthorized): n/a

#### `TEST(IngestionErrorTest, OkDefault)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:27
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionErrorTest): n/a
  - `<unnamed>` (OkDefault): n/a

#### `TEST(IngestionErrorTest, RetryableOnRateLimit)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:67
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionErrorTest): n/a
  - `<unnamed>` (RetryableOnRateLimit): n/a

#### `TEST(IngestionErrorTest, RetryableOnServerError)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:60
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionErrorTest): n/a
  - `<unnamed>` (RetryableOnServerError): n/a

#### `TEST(IngestionErrorTest, RetryableOnTimeout)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:53
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionErrorTest): n/a
  - `<unnamed>` (RetryableOnTimeout): n/a

#### `TEST(IngestionErrorTest, WarningNotFatal)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:44
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionErrorTest): n/a
  - `<unnamed>` (WarningNotFatal): n/a

#### `TEST(IngestionManagerErrorsTest, IngestSourceDisabled)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:193
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerErrorsTest): n/a
  - `<unnamed>` (IngestSourceDisabled): n/a

#### `TEST(IngestionManagerErrorsTest, IngestSourceNotFound)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:183
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerErrorsTest): n/a
  - `<unnamed>` (IngestSourceNotFound): n/a

#### `TEST(IngestionManagerErrorsTest, IngestSourceUnsupportedType)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:211
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerErrorsTest): n/a
  - `<unnamed>` (IngestSourceUnsupportedType): n/a

#### `TEST(IngestionManagerParallelTest, IngestAllParallelNoSources)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:235
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerParallelTest): n/a
  - `<unnamed>` (IngestAllParallelNoSources): n/a

#### `TEST(IngestionManagerParallelTest, IngestAllParallelWithDisabledSources)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:244
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerParallelTest): n/a
  - `<unnamed>` (IngestAllParallelWithDisabledSources): n/a

#### `TEST(IngestionManagerRetryTest, SetRetryConfigNoThrow)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:332
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerRetryTest): n/a
  - `<unnamed>` (SetRetryConfigNoThrow): n/a

#### `TEST(IngestionMetricsTest, DefaultZero)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:171
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionMetricsTest): n/a
  - `<unnamed>` (DefaultZero): n/a

#### `TEST(IngestionStatsTest, AddErrorAccumulates)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:92
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionStatsTest): n/a
  - `<unnamed>` (AddErrorAccumulates): n/a

#### `TEST(IngestionStatsTest, AddMultipleErrors)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:109
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionStatsTest): n/a
  - `<unnamed>` (AddMultipleErrors): n/a

#### `TEST(IngestionStatsTest, ErrorMessageSetOnFirstSevereError)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:122
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionStatsTest): n/a
  - `<unnamed>` (ErrorMessageSetOnFirstSevereError): n/a

#### `TEST(RetryConfigTest, CustomValues)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:152
- Brief: n/a
- Parameters:
  - `<unnamed>` (RetryConfigTest): n/a
  - `<unnamed>` (CustomValues): n/a

#### `TEST(RetryConfigTest, Defaults)`
- Source: `tests/ingestion/test_ingestion_errors.cpp`:143
- Brief: n/a
- Parameters:
  - `<unnamed>` (RetryConfigTest): n/a
  - `<unnamed>` (Defaults): n/a

### test_ingestion_features.cpp

#### `TEST(BinaryConverterTest, DefaultValues)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:494
- Brief: n/a
- Parameters:
  - `<unnamed>` (BinaryConverterTest): n/a
  - `<unnamed>` (DefaultValues): n/a

#### `TEST(BinaryConverterTest, MagicDetectionCanBeDisabled)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:582
- Brief: n/a
- Parameters:
  - `<unnamed>` (BinaryConverterTest): n/a
  - `<unnamed>` (MagicDetectionCanBeDisabled): n/a

#### `TEST(BinaryConverterTest, PdfDetectedByMagicNotExtension)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:555
- Brief: n/a
- Parameters:
  - `<unnamed>` (BinaryConverterTest): n/a
  - `<unnamed>` (PdfDetectedByMagicNotExtension): n/a

#### `TEST(BinaryConverterTest, PdfWithDisabledConverterSkippedSilently)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:530
- Brief: n/a
- Parameters:
  - `<unnamed>` (BinaryConverterTest): n/a
  - `<unnamed>` (PdfWithDisabledConverterSkippedSilently): n/a

#### `TEST(BinaryConverterTest, SetBinaryConverterDirectly)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:515
- Brief: n/a
- Parameters:
  - `<unnamed>` (BinaryConverterTest): n/a
  - `<unnamed>` (SetBinaryConverterDirectly): n/a

#### `TEST(BinaryConverterTest, SetBinaryConverterViaApi)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:501
- Brief: n/a
- Parameters:
  - `<unnamed>` (BinaryConverterTest): n/a
  - `<unnamed>` (SetBinaryConverterViaApi): n/a

#### `TEST(BinaryMimeDetectionTest, DetectDocxByMagic)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:461
- Brief: n/a
- Parameters:
  - `<unnamed>` (BinaryMimeDetectionTest): n/a
  - `<unnamed>` (DetectDocxByMagic): n/a

#### `TEST(BinaryMimeDetectionTest, DetectPdfByMagic)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:456
- Brief: n/a
- Parameters:
  - `<unnamed>` (BinaryMimeDetectionTest): n/a
  - `<unnamed>` (DetectPdfByMagic): n/a

#### `TEST(BinaryMimeDetectionTest, UnknownForGenericZip)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:480
- Brief: n/a
- Parameters:
  - `<unnamed>` (BinaryMimeDetectionTest): n/a
  - `<unnamed>` (UnknownForGenericZip): n/a

#### `TEST(BinaryMimeDetectionTest, UnknownForPlainText)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:476
- Brief: n/a
- Parameters:
  - `<unnamed>` (BinaryMimeDetectionTest): n/a
  - `<unnamed>` (UnknownForPlainText): n/a

#### `TEST(BinaryMimeDetectionTest, UnknownForShortBuffer)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:471
- Brief: n/a
- Parameters:
  - `<unnamed>` (BinaryMimeDetectionTest): n/a
  - `<unnamed>` (UnknownForShortBuffer): n/a

#### `TEST(FileSystemIngesterFormatsTest, CsvFileIngested)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:326
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIngesterFormatsTest): n/a
  - `<unnamed>` (CsvFileIngested): n/a

#### `TEST(FileSystemIngesterFormatsTest, DocxSkippedWithoutError)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:384
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIngesterFormatsTest): n/a
  - `<unnamed>` (DocxSkippedWithoutError): n/a

#### `TEST(FileSystemIngesterFormatsTest, HtmlFileFallbackIngested)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:289
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIngesterFormatsTest): n/a
  - `<unnamed>` (HtmlFileFallbackIngested): n/a

#### `TEST(FileSystemIngesterFormatsTest, JsonFileIngested)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:270
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIngesterFormatsTest): n/a
  - `<unnamed>` (JsonFileIngested): n/a

#### `TEST(FileSystemIngesterFormatsTest, MdFileIngested)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:344
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIngesterFormatsTest): n/a
  - `<unnamed>` (MdFileIngested): n/a

#### `TEST(FileSystemIngesterFormatsTest, MultiFormatDirectory)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:406
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIngesterFormatsTest): n/a
  - `<unnamed>` (MultiFormatDirectory): n/a

#### `TEST(FileSystemIngesterFormatsTest, PdfSkippedWithoutError)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:362
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIngesterFormatsTest): n/a
  - `<unnamed>` (PdfSkippedWithoutError): n/a

#### `TEST(FileSystemIngesterFormatsTest, XmlFileIngested)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:308
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIngesterFormatsTest): n/a
  - `<unnamed>` (XmlFileIngested): n/a

#### `TEST(IngestionManagerDryRunTest, DefaultNotDryRun)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:80
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerDryRunTest): n/a
  - `<unnamed>` (DefaultNotDryRun): n/a

#### `TEST(IngestionManagerDryRunTest, DryRunNoSourcesReturnsEmptyReport)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:107
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerDryRunTest): n/a
  - `<unnamed>` (DryRunNoSourcesReturnsEmptyReport): n/a

#### `TEST(IngestionManagerDryRunTest, DryRunWithFilesystemSource)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:116
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerDryRunTest): n/a
  - `<unnamed>` (DryRunWithFilesystemSource): n/a

#### `TEST(IngestionManagerDryRunTest, IngestAllFlagPropagated)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:99
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerDryRunTest): n/a
  - `<unnamed>` (IngestAllFlagPropagated): n/a

#### `TEST(IngestionManagerDryRunTest, SetDryRunToggle)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:91
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerDryRunTest): n/a
  - `<unnamed>` (SetDryRunToggle): n/a

#### `TEST(IngestionManagerDryRunTest, SetDryRunTrue)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:85
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerDryRunTest): n/a
  - `<unnamed>` (SetDryRunTrue): n/a

#### `TEST(IngestionManagerQuarantineTest, ClearEmptyIsNoOp)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:161
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerQuarantineTest): n/a
  - `<unnamed>` (ClearEmptyIsNoOp): n/a

#### `TEST(IngestionManagerQuarantineTest, DismissNonExistentReturnsFalse)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:156
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerQuarantineTest): n/a
  - `<unnamed>` (DismissNonExistentReturnsFalse): n/a

#### `TEST(IngestionManagerQuarantineTest, InitiallyEmpty)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:151
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerQuarantineTest): n/a
  - `<unnamed>` (InitiallyEmpty): n/a

#### `TEST(IngestionMetricsExporterTest, CustomPrefix)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:201
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionMetricsExporterTest): n/a
  - `<unnamed>` (CustomPrefix): n/a

#### `TEST(IngestionMetricsExporterTest, DefaultPrefix)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:171
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionMetricsExporterTest): n/a
  - `<unnamed>` (DefaultPrefix): n/a

#### `TEST(IngestionMetricsExporterTest, HelpsAndTypesPresent)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:246
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionMetricsExporterTest): n/a
  - `<unnamed>` (HelpsAndTypesPresent): n/a

#### `TEST(IngestionMetricsExporterTest, LabelEscaping)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:235
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionMetricsExporterTest): n/a
  - `<unnamed>` (LabelEscaping): n/a

#### `TEST(IngestionMetricsExporterTest, ReportExport)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:212
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionMetricsExporterTest): n/a
  - `<unnamed>` (ReportExport): n/a

#### `TEST(IngestionReportTest, DryRunFieldDefault)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:61
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionReportTest): n/a
  - `<unnamed>` (DryRunFieldDefault): n/a

#### `TEST(IngestionReportTest, QuarantineVectorUsable)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:67
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionReportTest): n/a
  - `<unnamed>` (QuarantineVectorUsable): n/a

#### `TEST(IsConverterSafeTest, EmptyConverterIsSafe)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:622
- Brief: n/a
- Parameters:
  - `<unnamed>` (IsConverterSafeTest): n/a
  - `<unnamed>` (EmptyConverterIsSafe): n/a

#### `TEST(IsConverterSafeTest, InjectionAmpersandRejected)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:637
- Brief: n/a
- Parameters:
  - `<unnamed>` (IsConverterSafeTest): n/a
  - `<unnamed>` (InjectionAmpersandRejected): n/a

#### `TEST(IsConverterSafeTest, InjectionBacktickRejected)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:647
- Brief: n/a
- Parameters:
  - `<unnamed>` (IsConverterSafeTest): n/a
  - `<unnamed>` (InjectionBacktickRejected): n/a

#### `TEST(IsConverterSafeTest, InjectionDollarRejected)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:642
- Brief: n/a
- Parameters:
  - `<unnamed>` (IsConverterSafeTest): n/a
  - `<unnamed>` (InjectionDollarRejected): n/a

#### `TEST(IsConverterSafeTest, InjectionNewlineRejected)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:656
- Brief: n/a
- Parameters:
  - `<unnamed>` (IsConverterSafeTest): n/a
  - `<unnamed>` (InjectionNewlineRejected): n/a

#### `TEST(IsConverterSafeTest, InjectionPipeRejected)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:627
- Brief: n/a
- Parameters:
  - `<unnamed>` (IsConverterSafeTest): n/a
  - `<unnamed>` (InjectionPipeRejected): n/a

#### `TEST(IsConverterSafeTest, InjectionRedirectRejected)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:651
- Brief: n/a
- Parameters:
  - `<unnamed>` (IsConverterSafeTest): n/a
  - `<unnamed>` (InjectionRedirectRejected): n/a

#### `TEST(IsConverterSafeTest, InjectionSemicolonRejected)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:632
- Brief: n/a
- Parameters:
  - `<unnamed>` (IsConverterSafeTest): n/a
  - `<unnamed>` (InjectionSemicolonRejected): n/a

#### `TEST(IsConverterSafeTest, SafeConverterNames)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:612
- Brief: n/a
- Parameters:
  - `<unnamed>` (IsConverterSafeTest): n/a
  - `<unnamed>` (SafeConverterNames): n/a

#### `TEST(IsConverterSafeTest, UnsafeConverterSilentlySkippedForDocx)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:693
- Brief: n/a
- Parameters:
  - `<unnamed>` (IsConverterSafeTest): n/a
  - `<unnamed>` (UnsafeConverterSilentlySkippedForDocx): n/a

#### `TEST(IsConverterSafeTest, UnsafeConverterSilentlySkippedForPdf)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:661
- Brief: n/a
- Parameters:
  - `<unnamed>` (IsConverterSafeTest): n/a
  - `<unnamed>` (UnsafeConverterSilentlySkippedForPdf): n/a

#### `TEST(QuarantineEntryTest, DefaultValues)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:28
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineEntryTest): n/a
  - `<unnamed>` (DefaultValues): n/a

#### `TEST(QuarantineEntryTest, FieldAssignment)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:42
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineEntryTest): n/a
  - `<unnamed>` (FieldAssignment): n/a

#### `std::filesystem::path makeTempFile(const std::string &name, const std::string &content)`
- Source: `tests/ingestion/test_ingestion_features.cpp`:262
- Brief: n/a
- Parameters:
  - `name` (const std::string &): n/a
  - `content` (const std::string &): n/a

### test_ingestion_highcardinality_stress.cpp

#### `TEST(IngestionHighCardinalityStress, BackpressureEdgeCaseStress)`
- Source: `tests/ingestion/test_ingestion_highcardinality_stress.cpp`:172
- Brief: BackpressureEdgeCaseStress.
- Parameters:
  - `<unnamed>` (IngestionHighCardinalityStress): n/a
  - `<unnamed>` (BackpressureEdgeCaseStress): n/a
- Details: Fills the pipeline to capacity from 4 threads, then drains, and repeats 10 cycles. Asserts that each cycle's backpressure drop count is bounded and the pipeline recovers cleanly.

#### `TEST(IngestionHighCardinalityStress, ConcurrentSchemaValidationStress)`
- Source: `tests/ingestion/test_ingestion_highcardinality_stress.cpp`:140
- Brief: ConcurrentSchemaValidationStress.
- Parameters:
  - `<unnamed>` (IngestionHighCardinalityStress): n/a
  - `<unnamed>` (ConcurrentSchemaValidationStress): n/a
- Details: Runs schema validation over 500 000 records from 8 concurrent threads. Asserts zero validation failures.

#### `TEST(IngestionHighCardinalityStress, HighCardinalityRecordIngest)`
- Source: `tests/ingestion/test_ingestion_highcardinality_stress.cpp`:103
- Brief: HighCardinalityRecordIngest.
- Parameters:
  - `<unnamed>` (IngestionHighCardinalityStress): n/a
  - `<unnamed>` (HighCardinalityRecordIngest): n/a
- Details: Ingests 1 000 000 records from 8 concurrent producer threads into the in-process pipeline stub. Asserts that at least 1 000 000 records are either enqueued or counted as backpressure drops (no silent losses).

### test_ingestion_inference_backend.cpp

#### `TEST(InferenceBackend, IB01_Null_IsAvailable_ReturnsFalse)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:86
- Brief: n/a
- Parameters:
  - `<unnamed>` (InferenceBackend): n/a
  - `<unnamed>` (IB01_Null_IsAvailable_ReturnsFalse): n/a

#### `TEST(InferenceBackend, IB02_Null_Generate_ReturnsEmptyString)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:91
- Brief: n/a
- Parameters:
  - `<unnamed>` (InferenceBackend): n/a
  - `<unnamed>` (IB02_Null_Generate_ReturnsEmptyString): n/a

#### `TEST(InferenceBackend, IB03_Null_Description_NonEmpty)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:96
- Brief: n/a
- Parameters:
  - `<unnamed>` (InferenceBackend): n/a
  - `<unnamed>` (IB03_Null_Description_NonEmpty): n/a

#### `TEST(InferenceBackend, IB03b_NullText_CallbackBridge_OverridesGenerateAndAvailability)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:101
- Brief: n/a
- Parameters:
  - `<unnamed>` (InferenceBackend): n/a
  - `<unnamed>` (IB03b_NullText_CallbackBridge_OverridesGenerateAndAvailability): n/a

#### `TEST(InferenceBackend, IB04_Polymorphism_ViaSharedPtr)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:116
- Brief: n/a
- Parameters:
  - `<unnamed>` (InferenceBackend): n/a
  - `<unnamed>` (IB04_Polymorphism_ViaSharedPtr): n/a

#### `TEST(InferenceBackend, IB04b_NullEmbedding_CallbackBridge_OverridesEmbedAndAvailability)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:123
- Brief: n/a
- Parameters:
  - `<unnamed>` (InferenceBackend): n/a
  - `<unnamed>` (IB04b_NullEmbedding_CallbackBridge_OverridesEmbedAndAvailability): n/a

#### `TEST(InferenceBackend, IB05_DefaultAdapter_UsesNullBackend)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:145
- Brief: n/a
- Parameters:
  - `<unnamed>` (InferenceBackend): n/a
  - `<unnamed>` (IB05_DefaultAdapter_UsesNullBackend): n/a

#### `TEST(InferenceBackend, IB06_DefaultAdapter_IsLlmAvailable_False)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:151
- Brief: n/a
- Parameters:
  - `<unnamed>` (InferenceBackend): n/a
  - `<unnamed>` (IB06_DefaultAdapter_IsLlmAvailable_False): n/a

#### `TEST(InferenceBackend, IB07_DefaultAdapter_BuildExtractorFn_Empty)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:156
- Brief: n/a
- Parameters:
  - `<unnamed>` (InferenceBackend): n/a
  - `<unnamed>` (IB07_DefaultAdapter_BuildExtractorFn_Empty): n/a

#### `TEST(InferenceBackend, IB08_InjectedAvailableBackend_IsLlmAvailableTrue)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:167
- Brief: n/a
- Parameters:
  - `<unnamed>` (InferenceBackend): n/a
  - `<unnamed>` (IB08_InjectedAvailableBackend_IsLlmAvailableTrue): n/a

#### `TEST(InferenceBackend, IB09_InjectedAvailableBackend_NonEmptyExtractorFn)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:173
- Brief: n/a
- Parameters:
  - `<unnamed>` (InferenceBackend): n/a
  - `<unnamed>` (IB09_InjectedAvailableBackend_NonEmptyExtractorFn): n/a

#### `TEST(InferenceBackend, IB10_ExtractorFn_CallsBackendGenerate)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:180
- Brief: n/a
- Parameters:
  - `<unnamed>` (InferenceBackend): n/a
  - `<unnamed>` (IB10_ExtractorFn_CallsBackendGenerate): n/a

#### `TEST(InferenceBackend, IB11_NullptrBackendInjection_FallsBackToNull)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:193
- Brief: n/a
- Parameters:
  - `<unnamed>` (InferenceBackend): n/a
  - `<unnamed>` (IB11_NullptrBackendInjection_FallsBackToNull): n/a

#### `TEST(InferenceBackend, IB12_ThrowingBackend_ExceptionCaughtInExtractorFn)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:201
- Brief: n/a
- Parameters:
  - `<unnamed>` (InferenceBackend): n/a
  - `<unnamed>` (IB12_ThrowingBackend_ExceptionCaughtInExtractorFn): n/a

#### `TEST(IngestionManagerSoC, IM01_DefaultGetBackend_ReturnsNullBackend)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:323
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerSoC): n/a
  - `<unnamed>` (IM01_DefaultGetBackend_ReturnsNullBackend): n/a

#### `TEST(IngestionManagerSoC, IM02_SetNullptr_ResetsToNullBackend)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:330
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerSoC): n/a
  - `<unnamed>` (IM02_SetNullptr_ResetsToNullBackend): n/a

#### `TEST(IngestionManagerSoC, IM03_SetBackend_StoresProvidedBackend)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:338
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerSoC): n/a
  - `<unnamed>` (IM03_SetBackend_StoresProvidedBackend): n/a

#### `TEST(IngestionManagerSoC, IM04_RunLegalExtraction_UnavailableBackend_NocrashRegexFallback)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:347
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerSoC): n/a
  - `<unnamed>` (IM04_RunLegalExtraction_UnavailableBackend_NocrashRegexFallback): n/a

#### `TEST(IngestionManagerSoC, IM05_RunLegalExtraction_AvailableBackend_CallsGenerate)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:361
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerSoC): n/a
  - `<unnamed>` (IM05_RunLegalExtraction_AvailableBackend_CallsGenerate): n/a

#### `TEST(SemanticValidatorSoC, SE01_DefaultExtractorUsesRegex)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:225
- Brief: n/a
- Parameters:
  - `<unnamed>` (SemanticValidatorSoC): n/a
  - `<unnamed>` (SE01_DefaultExtractorUsesRegex): n/a

#### `TEST(SemanticValidatorSoC, SE02_SetExtractor_DefaultDeonticExtractor)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:233
- Brief: n/a
- Parameters:
  - `<unnamed>` (SemanticValidatorSoC): n/a
  - `<unnamed>` (SE02_SetExtractor_DefaultDeonticExtractor): n/a

#### `TEST(SemanticValidatorSoC, SE03_SetExtractor_LlmBackedExtractorFromStubAdapter)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:243
- Brief: n/a
- Parameters:
  - `<unnamed>` (SemanticValidatorSoC): n/a
  - `<unnamed>` (SE03_SetExtractor_LlmBackedExtractorFromStubAdapter): n/a

#### `TEST(SemanticValidatorSoC, SE04_SetExtractor_LlmBackedExtractor_CallsBackend)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:252
- Brief: n/a
- Parameters:
  - `<unnamed>` (SemanticValidatorSoC): n/a
  - `<unnamed>` (SE04_SetExtractor_LlmBackedExtractor_CallsBackend): n/a

#### `TEST(SemanticValidatorSoC, SE05_SetExtractor_TwiceReplacesExtractor)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:267
- Brief: n/a
- Parameters:
  - `<unnamed>` (SemanticValidatorSoC): n/a
  - `<unnamed>` (SE05_SetExtractor_TwiceReplacesExtractor): n/a

#### `TEST(SemanticValidatorSoC, SE06_ExtractDocument_Works_After_SetExtractor)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:285
- Brief: n/a
- Parameters:
  - `<unnamed>` (SemanticValidatorSoC): n/a
  - `<unnamed>` (SE06_ExtractDocument_Works_After_SetExtractor): n/a

#### `TEST(SemanticValidatorSoC, SE07_SemanticValidator_NoLlmIncludes)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:298
- Brief: n/a
- Parameters:
  - `<unnamed>` (SemanticValidatorSoC): n/a
  - `<unnamed>` (SE07_SemanticValidator_NoLlmIncludes): n/a

#### `TEST(SemanticValidatorSoC, SE08_UnavailableBackend_FallsBackToRegex)`
- Source: `tests/ingestion/test_ingestion_inference_backend.cpp`:305
- Brief: n/a
- Parameters:
  - `<unnamed>` (SemanticValidatorSoC): n/a
  - `<unnamed>` (SE08_UnavailableBackend_FallsBackToRegex): n/a

### test_ingestion_integration.cpp

#### `TEST(GenericApiIntegrationTest, ApiKeyForwardedInAuthHeader)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:510
- Brief: n/a
- Parameters:
  - `<unnamed>` (GenericApiIntegrationTest): n/a
  - `<unnamed>` (ApiKeyForwardedInAuthHeader): n/a

#### `TEST(GenericApiIntegrationTest, CaBundlePathFromOptions)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:816
- Brief: n/a
- Parameters:
  - `<unnamed>` (GenericApiIntegrationTest): n/a
  - `<unnamed>` (CaBundlePathFromOptions): n/a

#### `TEST(GenericApiIntegrationTest, CaBundlePathViaRetryConfig)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:842
- Brief: n/a
- Parameters:
  - `<unnamed>` (GenericApiIntegrationTest): n/a
  - `<unnamed>` (CaBundlePathViaRetryConfig): n/a

#### `TEST(GenericApiIntegrationTest, CursorModeEmptyFirstPageTerminates)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:561
- Brief: n/a
- Parameters:
  - `<unnamed>` (GenericApiIntegrationTest): n/a
  - `<unnamed>` (CursorModeEmptyFirstPageTerminates): n/a

#### `TEST(GenericApiIntegrationTest, CursorPaginationThreePages)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:450
- Brief: n/a
- Parameters:
  - `<unnamed>` (GenericApiIntegrationTest): n/a
  - `<unnamed>` (CursorPaginationThreePages): n/a

#### `TEST(GenericApiIntegrationTest, DocumentCountEstimateFromApiResponse)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:586
- Brief: n/a
- Parameters:
  - `<unnamed>` (GenericApiIntegrationTest): n/a
  - `<unnamed>` (DocumentCountEstimateFromApiResponse): n/a

#### `TEST(GenericApiIntegrationTest, EmptyFirstPageProducesZeroDocs)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:537
- Brief: n/a
- Parameters:
  - `<unnamed>` (GenericApiIntegrationTest): n/a
  - `<unnamed>` (EmptyFirstPageProducesZeroDocs): n/a

#### `TEST(GenericApiIntegrationTest, MaxPagesLimitHonoured)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:485
- Brief: n/a
- Parameters:
  - `<unnamed>` (GenericApiIntegrationTest): n/a
  - `<unnamed>` (MaxPagesLimitHonoured): n/a

#### `TEST(GenericApiIntegrationTest, OffsetPaginationTwoPages)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:417
- Brief: n/a
- Parameters:
  - `<unnamed>` (GenericApiIntegrationTest): n/a
  - `<unnamed>` (OffsetPaginationTwoPages): n/a

#### `TEST(GenericApiIntegrationTest, PageSizeConfiguredViaSetPageSize)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:611
- Brief: n/a
- Parameters:
  - `<unnamed>` (GenericApiIntegrationTest): n/a
  - `<unnamed>` (PageSizeConfiguredViaSetPageSize): n/a

#### `TEST(HuggingFaceIntegrationTest, ApiTokenPropagatedViaOptions)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:321
- Brief: n/a
- Parameters:
  - `<unnamed>` (HuggingFaceIntegrationTest): n/a
  - `<unnamed>` (ApiTokenPropagatedViaOptions): n/a

#### `TEST(HuggingFaceIntegrationTest, BatchModeIngestViaManager)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:298
- Brief: n/a
- Parameters:
  - `<unnamed>` (HuggingFaceIntegrationTest): n/a
  - `<unnamed>` (BatchModeIngestViaManager): n/a

#### `TEST(HuggingFaceIntegrationTest, BatchSizeConfigured)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:353
- Brief: n/a
- Parameters:
  - `<unnamed>` (HuggingFaceIntegrationTest): n/a
  - `<unnamed>` (BatchSizeConfigured): n/a

#### `TEST(HuggingFaceIntegrationTest, CaBundlePathFromOptions)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:786
- Brief: n/a
- Parameters:
  - `<unnamed>` (HuggingFaceIntegrationTest): n/a
  - `<unnamed>` (CaBundlePathFromOptions): n/a

#### `TEST(HuggingFaceIntegrationTest, CaBundlePathViaRetryConfig)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:800
- Brief: n/a
- Parameters:
  - `<unnamed>` (HuggingFaceIntegrationTest): n/a
  - `<unnamed>` (CaBundlePathViaRetryConfig): n/a

#### `TEST(HuggingFaceIntegrationTest, DatasetSplitTrainVsTest)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:336
- Brief: n/a
- Parameters:
  - `<unnamed>` (HuggingFaceIntegrationTest): n/a
  - `<unnamed>` (DatasetSplitTrainVsTest): n/a

#### `TEST(HuggingFaceIntegrationTest, IsAvailableAndDocumentCount)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:382
- Brief: n/a
- Parameters:
  - `<unnamed>` (HuggingFaceIntegrationTest): n/a
  - `<unnamed>` (IsAvailableAndDocumentCount): n/a

#### `TEST(HuggingFaceIntegrationTest, ProgressCallbackFired)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:396
- Brief: n/a
- Parameters:
  - `<unnamed>` (HuggingFaceIntegrationTest): n/a
  - `<unnamed>` (ProgressCallbackFired): n/a

#### `TEST(HuggingFaceIntegrationTest, RetryConfigApplied)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:367
- Brief: n/a
- Parameters:
  - `<unnamed>` (HuggingFaceIntegrationTest): n/a
  - `<unnamed>` (RetryConfigApplied): n/a

#### `TEST(HuggingFaceIntegrationTest, StreamingModeIngestViaManager)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:310
- Brief: n/a
- Parameters:
  - `<unnamed>` (HuggingFaceIntegrationTest): n/a
  - `<unnamed>` (StreamingModeIngestViaManager): n/a

#### `TEST(MultiSourceIntegrationTest, AllThreeConnectorTypesInOneRun)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:638
- Brief: n/a
- Parameters:
  - `<unnamed>` (MultiSourceIntegrationTest): n/a
  - `<unnamed>` (AllThreeConnectorTypesInOneRun): n/a

#### `TEST(MultiSourceIntegrationTest, DisabledSourceSkippedInIngestAll)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:707
- Brief: n/a
- Parameters:
  - `<unnamed>` (MultiSourceIntegrationTest): n/a
  - `<unnamed>` (DisabledSourceSkippedInIngestAll): n/a

#### `TEST(MultiSourceIntegrationTest, IngestAllReportCorrelationIds)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:869
- Brief: n/a
- Parameters:
  - `<unnamed>` (MultiSourceIntegrationTest): n/a
  - `<unnamed>` (IngestAllReportCorrelationIds): n/a

#### `TEST(MultiSourceIntegrationTest, ParallelIngestionMultipleSources)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:741
- Brief: n/a
- Parameters:
  - `<unnamed>` (MultiSourceIntegrationTest): n/a
  - `<unnamed>` (ParallelIngestionMultipleSources): n/a

#### `TEST(RetryConfigTest, CaBundlePathCanBeSet)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:780
- Brief: n/a
- Parameters:
  - `<unnamed>` (RetryConfigTest): n/a
  - `<unnamed>` (CaBundlePathCanBeSet): n/a

#### `TEST(RetryConfigTest, CaBundlePathDefaultIsEmpty)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:775
- Brief: n/a
- Parameters:
  - `<unnamed>` (RetryConfigTest): n/a
  - `<unnamed>` (CaBundlePathDefaultIsEmpty): n/a

#### `TEST_F(FileSystemIntegrationTest, EmptyDirectoryProducesNoDocuments)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:194
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIntegrationTest): n/a
  - `<unnamed>` (EmptyDirectoryProducesNoDocuments): n/a

#### `TEST_F(FileSystemIntegrationTest, MixedFormatsDirectory)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:140
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIntegrationTest): n/a
  - `<unnamed>` (MixedFormatsDirectory): n/a

#### `TEST_F(FileSystemIntegrationTest, MultipleFilesystemSourcesViaIngestAll)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:211
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIntegrationTest): n/a
  - `<unnamed>` (MultipleFilesystemSourcesViaIngestAll): n/a

#### `TEST_F(FileSystemIntegrationTest, NonRecursiveSingleLevel)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:121
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIntegrationTest): n/a
  - `<unnamed>` (NonRecursiveSingleLevel): n/a

#### `TEST_F(FileSystemIntegrationTest, ProgressCallbackInvokedForEachDocument)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:166
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIntegrationTest): n/a
  - `<unnamed>` (ProgressCallbackInvokedForEachDocument): n/a

#### `TEST_F(FileSystemIntegrationTest, RecursiveDirectoryWalkMultiLevel)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:94
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIntegrationTest): n/a
  - `<unnamed>` (RecursiveDirectoryWalkMultiLevel): n/a

#### `TEST_F(FileSystemIntegrationTest, SingleFileSourceIngested)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:247
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIntegrationTest): n/a
  - `<unnamed>` (SingleFileSourceIngested): n/a

#### `std::string makeApiPage(int items_on_page, int total=0, const std::string &next_cursor="")`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:55
- Brief: n/a
- Parameters:
  - `items_on_page` (int): n/a
  - `total` (int): n/a
  - `next_cursor` (const std::string &): n/a

#### `fs::path makeDir(const std::string &name)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:39
- Brief: n/a
- Parameters:
  - `name` (const std::string &): n/a

#### `SourceConfig makeHfConfig(const std::string &source_id, const std::string &dataset, const std::string &split, bool streaming=false)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:269
- Brief: n/a
- Parameters:
  - `source_id` (const std::string &): n/a
  - `dataset` (const std::string &): n/a
  - `split` (const std::string &): n/a
  - `streaming` (bool): n/a

#### `ApiHttpGetFn makeHfHttpGetMock(size_t row_count=DEFAULT_HF_TEST_ROWS)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:289
- Brief: n/a
- Parameters:
  - `row_count` (size_t): n/a

#### `void writeFile(const fs::path &dir, const std::string &name, const std::string &content)`
- Source: `tests/ingestion/test_ingestion_integration.cpp`:45
- Brief: n/a
- Parameters:
  - `dir` (const fs::path &): n/a
  - `name` (const std::string &): n/a
  - `content` (const std::string &): n/a

### test_ingestion_kafka.cpp

#### `TEST(KafkaConnectorTest, AutoOffsetResetDefaultIsEarliest)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:490
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (AutoOffsetResetDefaultIsEarliest): n/a

#### `TEST(KafkaConnectorTest, AutoOffsetResetLatestInitializes)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:481
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (AutoOffsetResetLatestInitializes): n/a

#### `TEST(KafkaConnectorTest, AvroMagicByteStripped)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:279
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (AvroMagicByteStripped): n/a

#### `TEST(KafkaConnectorTest, BuilderWithKafkaSource)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:304
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (BuilderWithKafkaSource): n/a

#### `TEST(KafkaConnectorTest, BuilderWithKafkaSourceDefaultOptions)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:323
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (BuilderWithKafkaSourceDefaultOptions): n/a

#### `TEST(KafkaConnectorTest, CheckpointNotWrittenWithoutStore)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:404
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (CheckpointNotWrittenWithoutStore): n/a

#### `TEST(KafkaConnectorTest, CheckpointWrittenAfterMockIngest)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:372
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (CheckpointWrittenAfterMockIngest): n/a

#### `TEST(KafkaConnectorTest, ConsumerGroupIsConfigurable)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:432
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (ConsumerGroupIsConfigurable): n/a

#### `TEST(KafkaConnectorTest, EmptyBatchTerminates)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:199
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (EmptyBatchTerminates): n/a

#### `TEST(KafkaConnectorTest, GetDocumentCountAlwaysZero)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:88
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (GetDocumentCountAlwaysZero): n/a

#### `TEST(KafkaConnectorTest, IngestCustomTextField)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:129
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (IngestCustomTextField): n/a

#### `TEST(KafkaConnectorTest, IngestJsonMessages)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:106
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (IngestJsonMessages): n/a

#### `TEST(KafkaConnectorTest, IngestPlainTextMessages)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:144
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (IngestPlainTextMessages): n/a

#### `TEST(KafkaConnectorTest, IngestWithoutInitializationReturnsError)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:242
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (IngestWithoutInitializationReturnsError): n/a

#### `TEST(KafkaConnectorTest, InitializeEmptyBrokers)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:65
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (InitializeEmptyBrokers): n/a

#### `TEST(KafkaConnectorTest, InitializeEmptyTopic)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:75
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (InitializeEmptyTopic): n/a

#### `TEST(KafkaConnectorTest, InitializeValidConfig)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:50
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (InitializeValidConfig): n/a

#### `TEST(KafkaConnectorTest, InitializeWrongType)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:56
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (InitializeWrongType): n/a

#### `TEST(KafkaConnectorTest, IsAvailableWithMockReturnsTrue)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:94
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (IsAvailableWithMockReturnsTrue): n/a

#### `TEST(KafkaConnectorTest, MaxMessagesLimit)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:163
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (MaxMessagesLimit): n/a

#### `TEST(KafkaConnectorTest, MaxMessagesZeroMeansUnlimited)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:179
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (MaxMessagesZeroMeansUnlimited): n/a

#### `TEST(KafkaConnectorTest, MetricsExporterIncludesKafkaSourceType)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:338
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (MetricsExporterIncludesKafkaSourceType): n/a

#### `TEST(KafkaConnectorTest, ProgressCallbackInvoked)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:218
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (ProgressCallbackInvoked): n/a

#### `TEST(KafkaConnectorTest, SchemaRegistryUrlStoredForAvro)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:449
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (SchemaRegistryUrlStoredForAvro): n/a

#### `TEST(KafkaConnectorTest, SetRetryConfigDoesNotCrash)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:358
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (SetRetryConfigDoesNotCrash): n/a

#### `TEST(KafkaConnectorTest, SingleMessageProcessingLatencyBelow100ms)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:580
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (SingleMessageProcessingLatencyBelow100ms): n/a

#### `TEST(KafkaConnectorTest, StatsHaveElapsedTime)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:263
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (StatsHaveElapsedTime): n/a

#### `TEST(KafkaConnectorTest, ThroughputAtLeast100kMessagesPerSec)`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:520
- Brief: n/a
- Parameters:
  - `<unnamed>` (KafkaConnectorTest): n/a
  - `<unnamed>` (ThroughputAtLeast100kMessagesPerSec): n/a

#### `SourceConfig makeKafkaConfig(const std::string &brokers="localhost:9092", const std::string &topic="test_topic")`
- Source: `tests/ingestion/test_ingestion_kafka.cpp`:33
- Brief: n/a
- Parameters:
  - `brokers` (const std::string &): n/a
  - `topic` (const std::string &): n/a

### test_ingestion_lineage.cpp

#### `TEST(IngestionLineageRecordTest, AllLineageStatuses)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:64
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionLineageRecordTest): n/a
  - `<unnamed>` (AllLineageStatuses): n/a

#### `TEST(IngestionLineageRecordTest, DefaultValues)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:24
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionLineageRecordTest): n/a
  - `<unnamed>` (DefaultValues): n/a

#### `TEST(IngestionLineageRecordTest, FieldAssignment)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:38
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionLineageRecordTest): n/a
  - `<unnamed>` (FieldAssignment): n/a

#### `TEST(IngestionLineageStoreTest, Clear)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:141
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionLineageStoreTest): n/a
  - `<unnamed>` (Clear): n/a

#### `TEST(IngestionLineageStoreTest, EmptyByDefault)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:83
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionLineageStoreTest): n/a
  - `<unnamed>` (EmptyByDefault): n/a

#### `TEST(IngestionLineageStoreTest, GetByCorrelationId)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:126
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionLineageStoreTest): n/a
  - `<unnamed>` (GetByCorrelationId): n/a

#### `TEST(IngestionLineageStoreTest, GetBySource)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:110
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionLineageStoreTest): n/a
  - `<unnamed>` (GetBySource): n/a

#### `TEST(IngestionLineageStoreTest, RecordAndRetrieve)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:91
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionLineageStoreTest): n/a
  - `<unnamed>` (RecordAndRetrieve): n/a

#### `TEST(IngestionLineageStoreTest, ThreadSafeRecord)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:153
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionLineageStoreTest): n/a
  - `<unnamed>` (ThreadSafeRecord): n/a

#### `TEST(IngestionManagerLineageTest, ClearLineageRecords)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:261
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerLineageTest): n/a
  - `<unnamed>` (ClearLineageRecords): n/a

#### `TEST(IngestionManagerLineageTest, ConnectorVersionNotEmpty)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:365
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerLineageTest): n/a
  - `<unnamed>` (ConnectorVersionNotEmpty): n/a

#### `TEST(IngestionManagerLineageTest, DisabledByDefault)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:181
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerLineageTest): n/a
  - `<unnamed>` (DisabledByDefault): n/a

#### `TEST(IngestionManagerLineageTest, DryRunRecordsLineage)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:211
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerLineageTest): n/a
  - `<unnamed>` (DryRunRecordsLineage): n/a

#### `TEST(IngestionManagerLineageTest, EnableDisableToggle)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:186
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerLineageTest): n/a
  - `<unnamed>` (EnableDisableToggle): n/a

#### `TEST(IngestionManagerLineageTest, GetLineageRecordsByRun)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:239
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerLineageTest): n/a
  - `<unnamed>` (GetLineageRecordsByRun): n/a

#### `TEST(IngestionManagerLineageTest, GetLineageRecordsForUnknownSourceEmpty)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:280
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerLineageTest): n/a
  - `<unnamed>` (GetLineageRecordsForUnknownSourceEmpty): n/a

#### `TEST(IngestionManagerLineageTest, LineageRecordHasTransformationSteps)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:286
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerLineageTest): n/a
  - `<unnamed>` (LineageRecordHasTransformationSteps): n/a

#### `TEST(IngestionManagerLineageTest, MultipleSourcesProduceSeparateRecords)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:318
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerLineageTest): n/a
  - `<unnamed>` (MultipleSourcesProduceSeparateRecords): n/a

#### `TEST(IngestionManagerLineageTest, NoRecordsWhenDisabled)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:194
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerLineageTest): n/a
  - `<unnamed>` (NoRecordsWhenDisabled): n/a

#### `TEST(IngestionManagerLineageTest, SourceIdInLineageRecord)`
- Source: `tests/ingestion/test_ingestion_lineage.cpp`:340
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerLineageTest): n/a
  - `<unnamed>` (SourceIdInLineageRecord): n/a

### test_ingestion_llm_adapter.cpp

#### `TEST_F(LegalLlmAdapterConfigTest, ConstructorOverloadSetsFields)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:102
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterConfigTest): n/a
  - `<unnamed>` (ConstructorOverloadSetsFields): n/a

#### `TEST_F(LegalLlmAdapterConfigTest, DefaultConfigHasNoModel)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:73
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterConfigTest): n/a
  - `<unnamed>` (DefaultConfigHasNoModel): n/a

#### `TEST_F(LegalLlmAdapterConfigTest, SetConfigStoresAdapterPath)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:86
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterConfigTest): n/a
  - `<unnamed>` (SetConfigStoresAdapterPath): n/a

#### `TEST_F(LegalLlmAdapterConfigTest, SetConfigStoresModelPath)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:78
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterConfigTest): n/a
  - `<unnamed>` (SetConfigStoresModelPath): n/a

#### `TEST_F(LegalLlmAdapterConfigTest, SetConfigStoresTemperature)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:95
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterConfigTest): n/a
  - `<unnamed>` (SetConfigStoresTemperature): n/a

#### `TEST_F(LegalLlmAdapterJsonTest, ParseEmptyResponseProducesWarning)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:308
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterJsonTest): n/a
  - `<unnamed>` (ParseEmptyResponseProducesWarning): n/a

#### `TEST_F(LegalLlmAdapterJsonTest, ParseEntitiesWithMalformedEntry)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:329
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterJsonTest): n/a
  - `<unnamed>` (ParseEntitiesWithMalformedEntry): n/a

#### `TEST_F(LegalLlmAdapterJsonTest, ParseMalformedJsonProducesWarning)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:301
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterJsonTest): n/a
  - `<unnamed>` (ParseMalformedJsonProducesWarning): n/a

#### `TEST_F(LegalLlmAdapterJsonTest, ParsePermissionResponse)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:271
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterJsonTest): n/a
  - `<unnamed>` (ParsePermissionResponse): n/a

#### `TEST_F(LegalLlmAdapterJsonTest, ParseProhibitionResponse)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:282
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterJsonTest): n/a
  - `<unnamed>` (ParseProhibitionResponse): n/a

#### `TEST_F(LegalLlmAdapterJsonTest, ParseResponseMissingCategoryProducesWarning)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:314
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterJsonTest): n/a
  - `<unnamed>` (ParseResponseMissingCategoryProducesWarning): n/a

#### `TEST_F(LegalLlmAdapterJsonTest, ParseResponseUnknownCategoryProducesWarning)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:321
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterJsonTest): n/a
  - `<unnamed>` (ParseResponseUnknownCategoryProducesWarning): n/a

#### `TEST_F(LegalLlmAdapterJsonTest, ParseResponseWithPreamble)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:290
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterJsonTest): n/a
  - `<unnamed>` (ParseResponseWithPreamble): n/a

#### `TEST_F(LegalLlmAdapterJsonTest, ParseValidObligationResponse)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:253
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterJsonTest): n/a
  - `<unnamed>` (ParseValidObligationResponse): n/a

#### `TEST_F(LegalLlmAdapterPhase1Test, BuildExtractorFnEmptyWhenNoModel)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:126
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterPhase1Test): n/a
  - `<unnamed>` (BuildExtractorFnEmptyWhenNoModel): n/a

#### `TEST_F(LegalLlmAdapterPhase1Test, BuildExtractorReturnsWorkingRegexExtractor)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:131
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterPhase1Test): n/a
  - `<unnamed>` (BuildExtractorReturnsWorkingRegexExtractor): n/a

#### `TEST_F(LegalLlmAdapterPhase1Test, BuildExtractorReturnsWorkingRegexExtractorPermission)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:140
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterPhase1Test): n/a
  - `<unnamed>` (BuildExtractorReturnsWorkingRegexExtractorPermission): n/a

#### `TEST_F(LegalLlmAdapterPhase1Test, BuildExtractorReturnsWorkingRegexExtractorProhibition)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:147
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterPhase1Test): n/a
  - `<unnamed>` (BuildExtractorReturnsWorkingRegexExtractorProhibition): n/a

#### `TEST_F(LegalLlmAdapterPhase1Test, IsLlmAvailableFalseWhenNoModel)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:120
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterPhase1Test): n/a
  - `<unnamed>` (IsLlmAvailableFalseWhenNoModel): n/a

#### `TEST_F(LegalLlmAdapterPhase1Test, MoveAssignmentPreservesConfig)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:163
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterPhase1Test): n/a
  - `<unnamed>` (MoveAssignmentPreservesConfig): n/a

#### `TEST_F(LegalLlmAdapterPhase1Test, MoveConstructorPreservesConfig)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:154
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapterPhase1Test): n/a
  - `<unnamed>` (MoveConstructorPreservesConfig): n/a

#### `DeonticExtraction parseResponseViaAdapter(const std::string &json_text)`
- Source: `tests/ingestion/test_ingestion_llm_adapter.cpp`:191
- Brief: n/a
- Parameters:
  - `json_text` (const std::string &): n/a

### test_ingestion_manager_adapter.cpp

#### `TEST(IngestionManagerAdapterTest, DISABLED_BackwardCompatibility_SubmitArchive)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:557
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (DISABLED_BackwardCompatibility_SubmitArchive): n/a

#### `TEST(IngestionManagerAdapterTest, DISABLED_BackwardCompatibility_SubmitBatch)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:575
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (DISABLED_BackwardCompatibility_SubmitBatch): n/a

#### `TEST(IngestionManagerAdapterTest, DISABLED_BackwardCompatibility_SubmitFile)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:538
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (DISABLED_BackwardCompatibility_SubmitFile): n/a

#### `TEST(IngestionManagerAdapterTest, DISABLED_GetPlugin_NotFound)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:347
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (DISABLED_GetPlugin_NotFound): n/a

#### `TEST(IngestionManagerAdapterTest, DISABLED_GetPlugin_Success)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:335
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (DISABLED_GetPlugin_Success): n/a

#### `TEST(IngestionManagerAdapterTest, DISABLED_ListPlugins_Empty)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:355
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (DISABLED_ListPlugins_Empty): n/a

#### `TEST(IngestionManagerAdapterTest, DISABLED_LoadSourcesFromConfig_NotImplemented)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:598
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (DISABLED_LoadSourcesFromConfig_NotImplemented): n/a

#### `TEST(IngestionManagerAdapterTest, DISABLED_ProcessPluginJob_Integration)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:467
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (DISABLED_ProcessPluginJob_Integration): n/a

#### `TEST(IngestionManagerAdapterTest, DISABLED_ProcessPluginJob_MultipleJobs)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:498
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (DISABLED_ProcessPluginJob_MultipleJobs): n/a

#### `TEST(IngestionManagerAdapterTest, DISABLED_RegisterPlugin_MultiplePlugins)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:273
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (DISABLED_RegisterPlugin_MultiplePlugins): n/a

#### `TEST(IngestionManagerAdapterTest, DISABLED_RegisterPlugin_NullThrows)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:306
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (DISABLED_RegisterPlugin_NullThrows): n/a

#### `TEST(IngestionManagerAdapterTest, DISABLED_RegisterPlugin_Replace)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:289
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (DISABLED_RegisterPlugin_Replace): n/a

#### `TEST(IngestionManagerAdapterTest, DISABLED_RegisterPlugin_Success)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:268
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (DISABLED_RegisterPlugin_Success): n/a

#### `TEST(IngestionManagerAdapterTest, DISABLED_SubmitSourceJob_NotRunningThrows)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:367
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (DISABLED_SubmitSourceJob_NotRunningThrows): n/a

#### `TEST(IngestionManagerAdapterTest, DISABLED_SubmitSourceJob_PluginNotFoundThrows)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:384
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (DISABLED_SubmitSourceJob_PluginNotFoundThrows): n/a

#### `TEST(IngestionManagerAdapterTest, DISABLED_SubmitSourceJob_Success)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:400
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (DISABLED_SubmitSourceJob_Success): n/a

#### `TEST(IngestionManagerAdapterTest, DISABLED_SubmitSourceJob_WithAdditionalConfig)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:430
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (DISABLED_SubmitSourceJob_WithAdditionalConfig): n/a

#### `TEST(IngestionManagerAdapterTest, DISABLED_UnregisterPlugin_NotFound)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:327
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (DISABLED_UnregisterPlugin_NotFound): n/a

#### `TEST(IngestionManagerAdapterTest, DISABLED_UnregisterPlugin_Success)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:313
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (DISABLED_UnregisterPlugin_Success): n/a

#### `TEST(IngestionManagerAdapterTest, IngestionSource_FromJson)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:154
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (IngestionSource_FromJson): n/a

#### `TEST(IngestionManagerAdapterTest, IngestionSource_RoundTrip)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:178
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (IngestionSource_RoundTrip): n/a

#### `TEST(IngestionManagerAdapterTest, IngestionSource_ToJson)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:131
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (IngestionSource_ToJson): n/a

#### `TEST(IngestionManagerAdapterTest, MockPlugin_Config)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:252
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (MockPlugin_Config): n/a

#### `TEST(IngestionManagerAdapterTest, MockPlugin_EstimateJobSize)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:239
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (MockPlugin_EstimateJobSize): n/a

#### `TEST(IngestionManagerAdapterTest, MockPlugin_Interface)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:206
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (MockPlugin_Interface): n/a

#### `TEST(IngestionManagerAdapterTest, MockPlugin_ProcessJob)`
- Source: `tests/ingestion/test_ingestion_manager_adapter.cpp`:221
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerAdapterTest): n/a
  - `<unnamed>` (MockPlugin_ProcessJob): n/a

### test_ingestion_ner_llm.cpp

#### `TEST(IngestionLlmExtract, LE01_NoBackend_Warning_NoError)`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:200
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionLlmExtract): n/a
  - `<unnamed>` (LE01_NoBackend_Warning_NoError): n/a

#### `TEST(IngestionLlmExtract, LE02_NoPromptTemplate_Warning_Skip)`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:213
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionLlmExtract): n/a
  - `<unnamed>` (LE02_NoPromptTemplate_Warning_Skip): n/a

#### `TEST(IngestionLlmExtract, LE03_CanHandle_FalseForEmptyContext)`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:226
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionLlmExtract): n/a
  - `<unnamed>` (LE03_CanHandle_FalseForEmptyContext): n/a

#### `TEST(IngestionLlmExtract, LE04_AvailableBackend_PlaceholderReplaced_ResponseInExtra)`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:233
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionLlmExtract): n/a
  - `<unnamed>` (LE04_AvailableBackend_PlaceholderReplaced_ResponseInExtra): n/a

#### `TEST(IngestionLlmExtract, LE05_OutputEntities_JsonResponse_EntitiesAppended)`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:247
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionLlmExtract): n/a
  - `<unnamed>` (LE05_OutputEntities_JsonResponse_EntitiesAppended): n/a

#### `TEST(IngestionLlmExtract, LE06_OutputEntities_NonJsonResponse_NoCrash)`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:279
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionLlmExtract): n/a
  - `<unnamed>` (LE06_OutputEntities_NonJsonResponse_NoCrash): n/a

#### `TEST(IngestionNerDe, NE01_EmptyContext_NoError)`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:80
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionNerDe): n/a
  - `<unnamed>` (NE01_EmptyContext_NoError): n/a

#### `TEST(IngestionNerDe, NE02_ParagraphRef_ExtractsLawEntity)`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:88
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionNerDe): n/a
  - `<unnamed>` (NE02_ParagraphRef_ExtractsLawEntity): n/a

#### `TEST(IngestionNerDe, NE03_IsoDate_ExtractsDateEntity)`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:106
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionNerDe): n/a
  - `<unnamed>` (NE03_IsoDate_ExtractsDateEntity): n/a

#### `TEST(IngestionNerDe, NE04_NullBackend_NoLlm_OnlyRegex)`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:123
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionNerDe): n/a
  - `<unnamed>` (NE04_NullBackend_NoLlm_OnlyRegex): n/a

#### `TEST(IngestionNerDe, NE05_NullBackend_UseLlm_Warning_RegexStillRuns)`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:136
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionNerDe): n/a
  - `<unnamed>` (NE05_NullBackend_UseLlm_Warning_RegexStillRuns): n/a

#### `TEST(IngestionNerDe, NE06_ExtractsFromChunks)`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:146
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionNerDe): n/a
  - `<unnamed>` (NE06_ExtractsFromChunks): n/a

#### `TEST(IngestionNerDe, NE07_EntityTypeFilter_OrgOnly_NoDateEntities)`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:172
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionNerDe): n/a
  - `<unnamed>` (NE07_EntityTypeFilter_OrgOnly_NoDateEntities): n/a

#### `TEST(IngestionNerDe, NE08_LanguagePropagatedToContext)`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:185
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionNerDe): n/a
  - `<unnamed>` (NE08_LanguagePropagatedToContext): n/a

#### `StepConfig makeCfg(const nlohmann::json &cfg={})`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:57
- Brief: n/a
- Parameters:
  - `cfg` (const nlohmann::json &): n/a

#### `ExtractionContext makeCtx(const std::string &text="", const std::string &file_id="sha256:test")`
- Source: `tests/ingestion/test_ingestion_ner_llm.cpp`:48
- Brief: n/a
- Parameters:
  - `text` (const std::string &): n/a
  - `file_id` (const std::string &): n/a

### test_ingestion_oauth.cpp

#### `TEST(GenericApiConnectorOAuthTest, FailedTokenRefreshPropagatesError)`
- Source: `tests/ingestion/test_ingestion_oauth.cpp`:139
- Brief: n/a
- Parameters:
  - `<unnamed>` (GenericApiConnectorOAuthTest): n/a
  - `<unnamed>` (FailedTokenRefreshPropagatesError): n/a

#### `TEST(GenericApiConnectorOAuthTest, NoRefreshWhenOAuthNotConfigured)`
- Source: `tests/ingestion/test_ingestion_oauth.cpp`:207
- Brief: n/a
- Parameters:
  - `<unnamed>` (GenericApiConnectorOAuthTest): n/a
  - `<unnamed>` (NoRefreshWhenOAuthNotConfigured): n/a

#### `TEST(GenericApiConnectorOAuthTest, OAuthAccessTokenOverridesStaticApiKey)`
- Source: `tests/ingestion/test_ingestion_oauth.cpp`:233
- Brief: n/a
- Parameters:
  - `<unnamed>` (GenericApiConnectorOAuthTest): n/a
  - `<unnamed>` (OAuthAccessTokenOverridesStaticApiKey): n/a

#### `TEST(GenericApiConnectorOAuthTest, OAuthConfigViaSourceOptions)`
- Source: `tests/ingestion/test_ingestion_oauth.cpp`:260
- Brief: n/a
- Parameters:
  - `<unnamed>` (GenericApiConnectorOAuthTest): n/a
  - `<unnamed>` (OAuthConfigViaSourceOptions): n/a

#### `TEST(GenericApiConnectorOAuthTest, RefreshTokenRotationUpdatesToken)`
- Source: `tests/ingestion/test_ingestion_oauth.cpp`:168
- Brief: n/a
- Parameters:
  - `<unnamed>` (GenericApiConnectorOAuthTest): n/a
  - `<unnamed>` (RefreshTokenRotationUpdatesToken): n/a

#### `TEST(GenericApiConnectorOAuthTest, SuccessfulTokenRefreshOn401)`
- Source: `tests/ingestion/test_ingestion_oauth.cpp`:100
- Brief: n/a
- Parameters:
  - `<unnamed>` (GenericApiConnectorOAuthTest): n/a
  - `<unnamed>` (SuccessfulTokenRefreshOn401): n/a

#### `TEST(HuggingFaceConnectorOAuthTest, OAuthConfigIsRefreshable)`
- Source: `tests/ingestion/test_ingestion_oauth.cpp`:348
- Brief: n/a
- Parameters:
  - `<unnamed>` (HuggingFaceConnectorOAuthTest): n/a
  - `<unnamed>` (OAuthConfigIsRefreshable): n/a

#### `TEST(HuggingFaceConnectorOAuthTest, OAuthConfigViaSourceOptions)`
- Source: `tests/ingestion/test_ingestion_oauth.cpp`:361
- Brief: n/a
- Parameters:
  - `<unnamed>` (HuggingFaceConnectorOAuthTest): n/a
  - `<unnamed>` (OAuthConfigViaSourceOptions): n/a

#### `TEST(HuggingFaceConnectorOAuthTest, SetHttpPostForTestingAccepted)`
- Source: `tests/ingestion/test_ingestion_oauth.cpp`:383
- Brief: n/a
- Parameters:
  - `<unnamed>` (HuggingFaceConnectorOAuthTest): n/a
  - `<unnamed>` (SetHttpPostForTestingAccepted): n/a

#### `TEST(HuggingFaceConnectorOAuthTest, SuccessfulTokenRefreshBatchMode)`
- Source: `tests/ingestion/test_ingestion_oauth.cpp`:313
- Brief: n/a
- Parameters:
  - `<unnamed>` (HuggingFaceConnectorOAuthTest): n/a
  - `<unnamed>` (SuccessfulTokenRefreshBatchMode): n/a

#### `TEST(OAuthConfigTest, DefaultValues)`
- Source: `tests/ingestion/test_ingestion_oauth.cpp`:33
- Brief: n/a
- Parameters:
  - `<unnamed>` (OAuthConfigTest): n/a
  - `<unnamed>` (DefaultValues): n/a

#### `TEST(OAuthConfigTest, IsRefreshableFalseWhenEmpty)`
- Source: `tests/ingestion/test_ingestion_oauth.cpp`:42
- Brief: n/a
- Parameters:
  - `<unnamed>` (OAuthConfigTest): n/a
  - `<unnamed>` (IsRefreshableFalseWhenEmpty): n/a

#### `TEST(OAuthConfigTest, IsRefreshableFalseWithoutEndpoint)`
- Source: `tests/ingestion/test_ingestion_oauth.cpp`:47
- Brief: n/a
- Parameters:
  - `<unnamed>` (OAuthConfigTest): n/a
  - `<unnamed>` (IsRefreshableFalseWithoutEndpoint): n/a

#### `TEST(OAuthConfigTest, IsRefreshableFalseWithoutRefreshToken)`
- Source: `tests/ingestion/test_ingestion_oauth.cpp`:53
- Brief: n/a
- Parameters:
  - `<unnamed>` (OAuthConfigTest): n/a
  - `<unnamed>` (IsRefreshableFalseWithoutRefreshToken): n/a

#### `TEST(OAuthConfigTest, IsRefreshableTrueWhenBothSet)`
- Source: `tests/ingestion/test_ingestion_oauth.cpp`:59
- Brief: n/a
- Parameters:
  - `<unnamed>` (OAuthConfigTest): n/a
  - `<unnamed>` (IsRefreshableTrueWhenBothSet): n/a

#### `std::string makeApiPage()`
- Source: `tests/ingestion/test_ingestion_oauth.cpp`:83
- Brief: n/a
- Parameters: none

#### `SourceConfig makeApiSourceConfig(const std::string &source_id="test_api")`
- Source: `tests/ingestion/test_ingestion_oauth.cpp`:71
- Brief: n/a
- Parameters:
  - `source_id` (const std::string &): n/a

#### `SourceConfig makeHfSourceConfig()`
- Source: `tests/ingestion/test_ingestion_oauth.cpp`:303
- Brief: n/a
- Parameters: none

#### `std::string makeTokenResponse(const std::string &access_token, const std::string &new_refresh_token="")`
- Source: `tests/ingestion/test_ingestion_oauth.cpp`:89
- Brief: n/a
- Parameters:
  - `access_token` (const std::string &): n/a
  - `new_refresh_token` (const std::string &): n/a

### test_ingestion_object_storage.cpp

#### `TEST(ObjectStorageConnectorTest, AzureProviderInitializesCorrectly)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:396
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (AzureProviderInitializesCorrectly): n/a

#### `TEST(ObjectStorageConnectorTest, BuilderWithAzureSource)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:455
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (BuilderWithAzureSource): n/a

#### `TEST(ObjectStorageConnectorTest, BuilderWithGCSSource)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:443
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (BuilderWithGCSSource): n/a

#### `TEST(ObjectStorageConnectorTest, BuilderWithObjectStorageSource)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:408
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (BuilderWithObjectStorageSource): n/a

#### `TEST(ObjectStorageConnectorTest, BuilderWithObjectStorageSourceDefaultOptions)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:431
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (BuilderWithObjectStorageSourceDefaultOptions): n/a

#### `TEST(ObjectStorageConnectorTest, EmptyFetchCountedAsFailure)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:246
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (EmptyFetchCountedAsFailure): n/a

#### `TEST(ObjectStorageConnectorTest, EmptyListingTerminates)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:227
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (EmptyListingTerminates): n/a

#### `TEST(ObjectStorageConnectorTest, GCSProviderInitializesCorrectly)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:388
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (GCSProviderInitializesCorrectly): n/a

#### `TEST(ObjectStorageConnectorTest, GetDocumentCountAlwaysZero)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:104
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (GetDocumentCountAlwaysZero): n/a

#### `TEST(ObjectStorageConnectorTest, IngestJsonObjectsExtractTextField)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:148
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (IngestJsonObjectsExtractTextField): n/a

#### `TEST(ObjectStorageConnectorTest, IngestJsonObjectsFallbackWhenFieldAbsent)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:167
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (IngestJsonObjectsFallbackWhenFieldAbsent): n/a

#### `TEST(ObjectStorageConnectorTest, IngestPlainTextObjects)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:122
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (IngestPlainTextObjects): n/a

#### `TEST(ObjectStorageConnectorTest, IngestWithoutInitializationReturnsError)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:323
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (IngestWithoutInitializationReturnsError): n/a

#### `TEST(ObjectStorageConnectorTest, InitializeAzureValidConfig)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:81
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (InitializeAzureValidConfig): n/a

#### `TEST(ObjectStorageConnectorTest, InitializeEmptyBucket)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:95
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (InitializeEmptyBucket): n/a

#### `TEST(ObjectStorageConnectorTest, InitializeGCSValidConfig)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:76
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (InitializeGCSValidConfig): n/a

#### `TEST(ObjectStorageConnectorTest, InitializeS3ValidConfig)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:71
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (InitializeS3ValidConfig): n/a

#### `TEST(ObjectStorageConnectorTest, InitializeWrongType)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:86
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (InitializeWrongType): n/a

#### `TEST(ObjectStorageConnectorTest, IsAvailableWithMocksReturnsTrue)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:110
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (IsAvailableWithMocksReturnsTrue): n/a

#### `TEST(ObjectStorageConnectorTest, MaxKeysLimitEnforced)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:190
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (MaxKeysLimitEnforced): n/a

#### `TEST(ObjectStorageConnectorTest, MaxKeysZeroMeansUnlimited)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:206
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (MaxKeysZeroMeansUnlimited): n/a

#### `TEST(ObjectStorageConnectorTest, MetricsExporterIncludesObjectStorageSourceType)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:471
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (MetricsExporterIncludesObjectStorageSourceType): n/a

#### `TEST(ObjectStorageConnectorTest, NoMockNoSdkReturnsNotSupported)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:361
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (NoMockNoSdkReturnsNotSupported): n/a

#### `TEST(ObjectStorageConnectorTest, PathTraversalKeyRejected)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:270
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (PathTraversalKeyRejected): n/a

#### `TEST(ObjectStorageConnectorTest, PrefixOptionStoredInConfig)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:502
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (PrefixOptionStoredInConfig): n/a

#### `TEST(ObjectStorageConnectorTest, ProgressCallbackInvoked)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:298
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (ProgressCallbackInvoked): n/a

#### `TEST(ObjectStorageConnectorTest, SetRetryConfigDoesNotCrash)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:489
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (SetRetryConfigDoesNotCrash): n/a

#### `TEST(ObjectStorageConnectorTest, StatsHaveElapsedTime)`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:344
- Brief: n/a
- Parameters:
  - `<unnamed>` (ObjectStorageConnectorTest): n/a
  - `<unnamed>` (StatsHaveElapsedTime): n/a

#### `SourceConfig makeAzureConfig(const std::string &container="azure-container")`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:58
- Brief: n/a
- Parameters:
  - `container` (const std::string &): n/a

#### `SourceConfig makeGCSConfig(const std::string &bucket="gcs-bucket")`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:49
- Brief: n/a
- Parameters:
  - `bucket` (const std::string &): n/a

#### `SourceConfig makeS3Config(const std::string &bucket="test-bucket", const std::string &prefix="")`
- Source: `tests/ingestion/test_ingestion_object_storage.cpp`:36
- Brief: n/a
- Parameters:
  - `bucket` (const std::string &): n/a
  - `prefix` (const std::string &): n/a

### test_ingestion_plugin_api.cpp

#### `TEST(ConnectorPluginRegistryTest, CreateProducesDistinctInstances)`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:135
- Brief: n/a
- Parameters:
  - `<unnamed>` (ConnectorPluginRegistryTest): n/a
  - `<unnamed>` (CreateProducesDistinctInstances): n/a

#### `TEST(ConnectorPluginRegistryTest, ListPluginsSorted)`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:122
- Brief: n/a
- Parameters:
  - `<unnamed>` (ConnectorPluginRegistryTest): n/a
  - `<unnamed>` (ListPluginsSorted): n/a

#### `TEST(ConnectorPluginRegistryTest, OverwriteExistingFactory)`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:112
- Brief: n/a
- Parameters:
  - `<unnamed>` (ConnectorPluginRegistryTest): n/a
  - `<unnamed>` (OverwriteExistingFactory): n/a

#### `TEST(ConnectorPluginRegistryTest, RegisterAndCreate)`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:79
- Brief: n/a
- Parameters:
  - `<unnamed>` (ConnectorPluginRegistryTest): n/a
  - `<unnamed>` (RegisterAndCreate): n/a

#### `TEST(ConnectorPluginRegistryTest, UnknownNameReturnsNullptr)`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:91
- Brief: n/a
- Parameters:
  - `<unnamed>` (ConnectorPluginRegistryTest): n/a
  - `<unnamed>` (UnknownNameReturnsNullptr): n/a

#### `TEST(ConnectorPluginRegistryTest, UnregisterMissingReturnsFalse)`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:107
- Brief: n/a
- Parameters:
  - `<unnamed>` (ConnectorPluginRegistryTest): n/a
  - `<unnamed>` (UnregisterMissingReturnsFalse): n/a

#### `TEST(ConnectorPluginRegistryTest, UnregisterRemovesFactory)`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:97
- Brief: n/a
- Parameters:
  - `<unnamed>` (ConnectorPluginRegistryTest): n/a
  - `<unnamed>` (UnregisterRemovesFactory): n/a

#### `TEST(IngestionBuilderPluginTest, WithPluginSourceAndConnectorPlugin)`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:314
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderPluginTest): n/a
  - `<unnamed>` (WithPluginSourceAndConnectorPlugin): n/a

#### `TEST(IngestionBuilderPluginTest, WithPluginSourceSetsLocationAndOptions)`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:336
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderPluginTest): n/a
  - `<unnamed>` (WithPluginSourceSetsLocationAndOptions): n/a

#### `TEST(IngestionManagerPluginTest, IngestSourceMissingPluginNameOption)`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:200
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerPluginTest): n/a
  - `<unnamed>` (IngestSourceMissingPluginNameOption): n/a

#### `TEST(IngestionManagerPluginTest, IngestSourcePluginInitFailure)`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:235
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerPluginTest): n/a
  - `<unnamed>` (IngestSourcePluginInitFailure): n/a

#### `TEST(IngestionManagerPluginTest, IngestSourceUnregisteredPluginName)`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:214
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerPluginTest): n/a
  - `<unnamed>` (IngestSourceUnregisteredPluginName): n/a

#### `TEST(IngestionManagerPluginTest, IngestSourceWithPlugin)`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:177
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerPluginTest): n/a
  - `<unnamed>` (IngestSourceWithPlugin): n/a

#### `TEST(IngestionManagerPluginTest, PluginSourceCanUseFilesystemWorkflowMode)`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:253
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerPluginTest): n/a
  - `<unnamed>` (PluginSourceCanUseFilesystemWorkflowMode): n/a

#### `TEST(IngestionManagerPluginTest, RegisterAndList)`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:150
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerPluginTest): n/a
  - `<unnamed>` (RegisterAndList): n/a

#### `TEST(IngestionManagerPluginTest, UnregisterNonexistentReturnsFalse)`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:168
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerPluginTest): n/a
  - `<unnamed>` (UnregisterNonexistentReturnsFalse): n/a

#### `TEST(IngestionManagerPluginTest, UnregisterPlugin)`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:161
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerPluginTest): n/a
  - `<unnamed>` (UnregisterPlugin): n/a

#### `TEST(IngestionPluginSourceTypeTest, SourceTypeLabelViaMetrics)`
- Source: `tests/ingestion/test_ingestion_plugin_api.cpp`:365
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionPluginSourceTypeTest): n/a
  - `<unnamed>` (SourceTypeLabelViaMetrics): n/a

### test_ingestion_queue_saturation_stress.cpp

#### `TEST(IngestionQueueSaturationINGQ01, BasicEnqueueDequeue)`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:75
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionQueueSaturationINGQ01): n/a
  - `<unnamed>` (BasicEnqueueDequeue): n/a

#### `TEST(IngestionQueueSaturationINGQ02, QueueSaturationDetection)`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:90
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionQueueSaturationINGQ02): n/a
  - `<unnamed>` (QueueSaturationDetection): n/a

#### `TEST(IngestionQueueSaturationINGQ03, SaturationWarningThreshold)`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:111
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionQueueSaturationINGQ03): n/a
  - `<unnamed>` (SaturationWarningThreshold): n/a

#### `TEST(IngestionQueueSaturationINGQ04, StatePeakTracking)`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:128
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionQueueSaturationINGQ04): n/a
  - `<unnamed>` (StatePeakTracking): n/a

#### `TEST(IngestionQueueSaturationINGQ05, BlockingEnqueueWaitsForSpace)`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:154
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionQueueSaturationINGQ05): n/a
  - `<unnamed>` (BlockingEnqueueWaitsForSpace): n/a

#### `TEST(IngestionQueueSaturationINGQ06, EnqueueTimeoutOnProlongedSaturation)`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:183
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionQueueSaturationINGQ06): n/a
  - `<unnamed>` (EnqueueTimeoutOnProlongedSaturation): n/a

#### `TEST(IngestionQueueSaturationINGQ07, DequeueWithTimeout)`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:203
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionQueueSaturationINGQ07): n/a
  - `<unnamed>` (DequeueWithTimeout): n/a

#### `TEST(IngestionQueueSaturationINGQ08, TryDequeueNonBlocking)`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:217
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionQueueSaturationINGQ08): n/a
  - `<unnamed>` (TryDequeueNonBlocking): n/a

#### `TEST(IngestionQueueSaturationINGQ09, MemoryLimitEnforcement)`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:235
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionQueueSaturationINGQ09): n/a
  - `<unnamed>` (MemoryLimitEnforcement): n/a

#### `TEST(IngestionQueueSaturationINGQ10, MemoryUsageTracking)`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:254
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionQueueSaturationINGQ10): n/a
  - `<unnamed>` (MemoryUsageTracking): n/a

#### `TEST(IngestionQueueSaturationINGQ11, MemoryExhaustionState)`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:269
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionQueueSaturationINGQ11): n/a
  - `<unnamed>` (MemoryExhaustionState): n/a

#### `TEST(IngestionQueueSaturationINGQ12, MemoryRecoveryAfterDequeue)`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:290
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionQueueSaturationINGQ12): n/a
  - `<unnamed>` (MemoryRecoveryAfterDequeue): n/a

#### `TEST(IngestionQueueSaturationINGQ13, StressHighThroughput)`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:314
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionQueueSaturationINGQ13): n/a
  - `<unnamed>` (StressHighThroughput): n/a

#### `TEST(IngestionQueueSaturationINGQ14, StressMemoryExhaustionRecovery)`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:345
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionQueueSaturationINGQ14): n/a
  - `<unnamed>` (StressMemoryExhaustionRecovery): n/a

#### `TEST(IngestionQueueSaturationINGQ15, ResourceMonitorBasic)`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:381
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionQueueSaturationINGQ15): n/a
  - `<unnamed>` (ResourceMonitorBasic): n/a

#### `TEST(IngestionQueueSaturationINGQ16, ResourceMonitorDistributedClusterSize)`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:400
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionQueueSaturationINGQ16): n/a
  - `<unnamed>` (ResourceMonitorDistributedClusterSize): n/a

### test_ingestion_reconfig.cpp

#### `TEST(AdminApiReconfigureSourceTest, DelegatesToManager)`
- Source: `tests/ingestion/test_ingestion_reconfig.cpp`:251
- Brief: n/a
- Parameters:
  - `<unnamed>` (AdminApiReconfigureSourceTest): n/a
  - `<unnamed>` (DelegatesToManager): n/a

#### `TEST(AdminApiReconfigureSourceTest, ReturnsFalseForUnknownSource)`
- Source: `tests/ingestion/test_ingestion_reconfig.cpp`:275
- Brief: n/a
- Parameters:
  - `<unnamed>` (AdminApiReconfigureSourceTest): n/a
  - `<unnamed>` (ReturnsFalseForUnknownSource): n/a

#### `TEST(ReconfigureSourceTest, CanToggleEnabledFlag)`
- Source: `tests/ingestion/test_ingestion_reconfig.cpp`:82
- Brief: n/a
- Parameters:
  - `<unnamed>` (ReconfigureSourceTest): n/a
  - `<unnamed>` (CanToggleEnabledFlag): n/a

#### `TEST(ReconfigureSourceTest, ConcurrentReconfigureAndGetRegisteredSources)`
- Source: `tests/ingestion/test_ingestion_reconfig.cpp`:186
- Brief: n/a
- Parameters:
  - `<unnamed>` (ReconfigureSourceTest): n/a
  - `<unnamed>` (ConcurrentReconfigureAndGetRegisteredSources): n/a

#### `TEST(ReconfigureSourceTest, DoesNotAffectOtherSources)`
- Source: `tests/ingestion/test_ingestion_reconfig.cpp`:105
- Brief: n/a
- Parameters:
  - `<unnamed>` (ReconfigureSourceTest): n/a
  - `<unnamed>` (DoesNotAffectOtherSources): n/a

#### `TEST(ReconfigureSourceTest, ReturnsFalseForUnknownSource)`
- Source: `tests/ingestion/test_ingestion_reconfig.cpp`:20
- Brief: n/a
- Parameters:
  - `<unnamed>` (ReconfigureSourceTest): n/a
  - `<unnamed>` (ReturnsFalseForUnknownSource): n/a

#### `TEST(ReconfigureSourceTest, SourceIdPreservedRegardlessOfNewConfigId)`
- Source: `tests/ingestion/test_ingestion_reconfig.cpp`:58
- Brief: n/a
- Parameters:
  - `<unnamed>` (ReconfigureSourceTest): n/a
  - `<unnamed>` (SourceIdPreservedRegardlessOfNewConfigId): n/a

#### `TEST(ReconfigureSourceTest, ThreadSafeConcurrentReconfigure)`
- Source: `tests/ingestion/test_ingestion_reconfig.cpp`:146
- Brief: n/a
- Parameters:
  - `<unnamed>` (ReconfigureSourceTest): n/a
  - `<unnamed>` (ThreadSafeConcurrentReconfigure): n/a

#### `TEST(ReconfigureSourceTest, UpdatesExistingSource)`
- Source: `tests/ingestion/test_ingestion_reconfig.cpp`:32
- Brief: n/a
- Parameters:
  - `<unnamed>` (ReconfigureSourceTest): n/a
  - `<unnamed>` (UpdatesExistingSource): n/a

### test_ingestion_resilience.cpp

#### `TEST(IngestionAdminApiTest, DismissNonExistentQuarantineItem)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:445
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionAdminApiTest): n/a
  - `<unnamed>` (DismissNonExistentQuarantineItem): n/a

#### `TEST(IngestionAdminApiTest, HealthJsonDegradedWhenQuarantined)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:474
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionAdminApiTest): n/a
  - `<unnamed>` (HealthJsonDegradedWhenQuarantined): n/a

#### `TEST(IngestionAdminApiTest, HealthJsonHealthy)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:451
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionAdminApiTest): n/a
  - `<unnamed>` (HealthJsonHealthy): n/a

#### `TEST(IngestionAdminApiTest, HealthJsonWithSources)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:460
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionAdminApiTest): n/a
  - `<unnamed>` (HealthJsonWithSources): n/a

#### `TEST(IngestionAdminApiTest, ListQuarantineEmpty)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:439
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionAdminApiTest): n/a
  - `<unnamed>` (ListQuarantineEmpty): n/a

#### `TEST(IngestionAdminApiTest, ListSourcesEmpty)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:384
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionAdminApiTest): n/a
  - `<unnamed>` (ListSourcesEmpty): n/a

#### `TEST(IngestionAdminApiTest, ListSourcesWithRegistered)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:390
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionAdminApiTest): n/a
  - `<unnamed>` (ListSourcesWithRegistered): n/a

#### `TEST(IngestionAdminApiTest, PauseAndResumeSource)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:406
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionAdminApiTest): n/a
  - `<unnamed>` (PauseAndResumeSource): n/a

#### `TEST(IngestionAdminApiTest, PauseNonExistent)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:427
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionAdminApiTest): n/a
  - `<unnamed>` (PauseNonExistent): n/a

#### `TEST(IngestionAdminApiTest, ResumeNonExistent)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:433
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionAdminApiTest): n/a
  - `<unnamed>` (ResumeNonExistent): n/a

#### `TEST(IngestionManagerPauseResumeTest, PauseUnknownSource)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:554
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerPauseResumeTest): n/a
  - `<unnamed>` (PauseUnknownSource): n/a

#### `TEST(IngestionManagerPauseResumeTest, PausedSourceSkippedInIngestAll)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:564
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerPauseResumeTest): n/a
  - `<unnamed>` (PausedSourceSkippedInIngestAll): n/a

#### `TEST(IngestionManagerPauseResumeTest, ResumeUnknownSource)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:559
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerPauseResumeTest): n/a
  - `<unnamed>` (ResumeUnknownSource): n/a

#### `TEST(IngestionMetricsQuotaTest, DefaultZero)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:533
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionMetricsQuotaTest): n/a
  - `<unnamed>` (DefaultZero): n/a

#### `TEST(IngestionMetricsQuotaTest, QuotaViolationsIncrements)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:538
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionMetricsQuotaTest): n/a
  - `<unnamed>` (QuotaViolationsIncrements): n/a

#### `TEST(IngestionResilienceConcurrencyTest, ConcurrentQuarantineAccess)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:260
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionResilienceConcurrencyTest): n/a
  - `<unnamed>` (ConcurrentQuarantineAccess): n/a

#### `TEST(IngestionResilienceConcurrencyTest, ConcurrentRegisterAndList)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:235
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionResilienceConcurrencyTest): n/a
  - `<unnamed>` (ConcurrentRegisterAndList): n/a

#### `TEST(IngestionResilienceTest, BinaryNoise)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:139
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionResilienceTest): n/a
  - `<unnamed>` (BinaryNoise): n/a

#### `TEST(IngestionResilienceTest, EmptyJsonFile)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:76
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionResilienceTest): n/a
  - `<unnamed>` (EmptyJsonFile): n/a

#### `TEST(IngestionResilienceTest, EmptyTxtFile)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:58
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionResilienceTest): n/a
  - `<unnamed>` (EmptyTxtFile): n/a

#### `TEST(IngestionResilienceTest, LargeFile)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:198
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionResilienceTest): n/a
  - `<unnamed>` (LargeFile): n/a

#### `TEST(IngestionResilienceTest, MalformedHtml)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:108
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionResilienceTest): n/a
  - `<unnamed>` (MalformedHtml): n/a

#### `TEST(IngestionResilienceTest, MalformedXml)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:124
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionResilienceTest): n/a
  - `<unnamed>` (MalformedXml): n/a

#### `TEST(IngestionResilienceTest, NonExistentDirectory)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:217
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionResilienceTest): n/a
  - `<unnamed>` (NonExistentDirectory): n/a

#### `TEST(IngestionResilienceTest, NonUtf8Bytes)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:161
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionResilienceTest): n/a
  - `<unnamed>` (NonUtf8Bytes): n/a

#### `TEST(IngestionResilienceTest, PathTraversalAttempt)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:180
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionResilienceTest): n/a
  - `<unnamed>` (PathTraversalAttempt): n/a

#### `TEST(IngestionResilienceTest, TruncatedJson)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:92
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionResilienceTest): n/a
  - `<unnamed>` (TruncatedJson): n/a

#### `TEST(QuarantineRetrySuccessCountTest, DirectIncrementWorks)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:839
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetrySuccessCountTest): n/a
  - `<unnamed>` (DirectIncrementWorks): n/a

#### `TEST(QuarantineRetrySuccessCountTest, HealthJsonContainsRetrySuccesses)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:878
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetrySuccessCountTest): n/a
  - `<unnamed>` (HealthJsonContainsRetrySuccesses): n/a

#### `TEST(QuarantineRetrySuccessCountTest, IncrementedOnSuccessfulRetry)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:805
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetrySuccessCountTest): n/a
  - `<unnamed>` (IncrementedOnSuccessfulRetry): n/a

#### `TEST(QuarantineRetrySuccessCountTest, InitiallyZero)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:800
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetrySuccessCountTest): n/a
  - `<unnamed>` (InitiallyZero): n/a

#### `TEST(QuarantineRetrySuccessCountTest, NotIncrementedOnMiss)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:819
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetrySuccessCountTest): n/a
  - `<unnamed>` (NotIncrementedOnMiss): n/a

#### `TEST(QuarantineRetrySuccessCountTest, NotIncrementedOnPermanentlyFailed)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:826
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetrySuccessCountTest): n/a
  - `<unnamed>` (NotIncrementedOnPermanentlyFailed): n/a

#### `TEST(QuarantineRetrySuccessCountTest, PopulatedInIngestAllReport)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:846
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetrySuccessCountTest): n/a
  - `<unnamed>` (PopulatedInIngestAllReport): n/a

#### `TEST(QuarantineRetrySuccessCountTest, PrometheusCounterPresent)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:856
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetrySuccessCountTest): n/a
  - `<unnamed>` (PrometheusCounterPresent): n/a

#### `TEST(QuarantineRetrySuccessCountTest, RetryAllCountsSuccesses)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:891
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetrySuccessCountTest): n/a
  - `<unnamed>` (RetryAllCountsSuccesses): n/a

#### `TEST(QuarantineRetryTest, AddToQuarantineAddsEntry)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:747
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetryTest): n/a
  - `<unnamed>` (AddToQuarantineAddsEntry): n/a

#### `TEST(QuarantineRetryTest, DefaultQuarantineEntryFields)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:599
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetryTest): n/a
  - `<unnamed>` (DefaultQuarantineEntryFields): n/a

#### `TEST(QuarantineRetryTest, GetRetryConfigReturnsCurrentConfig)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:788
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetryTest): n/a
  - `<unnamed>` (GetRetryConfigReturnsCurrentConfig): n/a

#### `TEST(QuarantineRetryTest, RetryAllEmptyQueueReturnsZero)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:758
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetryTest): n/a
  - `<unnamed>` (RetryAllEmptyQueueReturnsZero): n/a

#### `TEST(QuarantineRetryTest, RetryAllSkipsPermanentlyFailed)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:764
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetryTest): n/a
  - `<unnamed>` (RetryAllSkipsPermanentlyFailed): n/a

#### `TEST(QuarantineRetryTest, RetryConfigDefaultBackOffValues)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:611
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetryTest): n/a
  - `<unnamed>` (RetryConfigDefaultBackOffValues): n/a

#### `TEST(QuarantineRetryTest, RetryConfigHasMaxQuarantineRetries)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:606
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetryTest): n/a
  - `<unnamed>` (RetryConfigHasMaxQuarantineRetries): n/a

#### `TEST(QuarantineRetryTest, RetryItemNotFound)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:618
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetryTest): n/a
  - `<unnamed>` (RetryItemNotFound): n/a

#### `TEST(QuarantineRetryTest, RetryMaxRetriesExhaustedMarksPermanentlyFailed)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:657
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetryTest): n/a
  - `<unnamed>` (RetryMaxRetriesExhaustedMarksPermanentlyFailed): n/a

#### `TEST(QuarantineRetryTest, RetryPermanentlyFailedItem)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:624
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetryTest): n/a
  - `<unnamed>` (RetryPermanentlyFailedItem): n/a

#### `TEST(QuarantineRetryTest, RetryWithRawPayloadSucceeds)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:642
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetryTest): n/a
  - `<unnamed>` (RetryWithRawPayloadSucceeds): n/a

#### `TEST(QuarantineRetryTest, UpdateNonExistentEntryReturnsFalse)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:740
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetryTest): n/a
  - `<unnamed>` (UpdateNonExistentEntryReturnsFalse): n/a

#### `TEST(QuarantineRetryTest, UpdateQuarantineEntryUpdatesFields)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:719
- Brief: n/a
- Parameters:
  - `<unnamed>` (QuarantineRetryTest): n/a
  - `<unnamed>` (UpdateQuarantineEntryUpdatesFields): n/a

#### `TEST(SourcePreviewTest, DefaultValues)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:282
- Brief: n/a
- Parameters:
  - `<unnamed>` (SourcePreviewTest): n/a
  - `<unnamed>` (DefaultValues): n/a

#### `TEST(SourcePreviewTest, PreviewCapAt100)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:341
- Brief: n/a
- Parameters:
  - `<unnamed>` (SourcePreviewTest): n/a
  - `<unnamed>` (PreviewCapAt100): n/a

#### `TEST(SourcePreviewTest, PreviewHuggingFaceReturnsEmpty)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:365
- Brief: n/a
- Parameters:
  - `<unnamed>` (SourcePreviewTest): n/a
  - `<unnamed>` (PreviewHuggingFaceReturnsEmpty): n/a

#### `TEST(SourcePreviewTest, PreviewSingleFile)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:297
- Brief: n/a
- Parameters:
  - `<unnamed>` (SourcePreviewTest): n/a
  - `<unnamed>` (PreviewSingleFile): n/a

#### `TEST(SourcePreviewTest, PreviewTruncationRespected)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:317
- Brief: n/a
- Parameters:
  - `<unnamed>` (SourcePreviewTest): n/a
  - `<unnamed>` (PreviewTruncationRespected): n/a

#### `TEST(SourcePreviewTest, PreviewUnregisteredSource)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:290
- Brief: n/a
- Parameters:
  - `<unnamed>` (SourcePreviewTest): n/a
  - `<unnamed>` (PreviewUnregisteredSource): n/a

#### `fs::path makeTmpBinaryFile(const std::string &name, const std::vector< unsigned char > &bytes)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:45
- Brief: n/a
- Parameters:
  - `name` (const std::string &): n/a
  - `bytes` (const std::vector< unsigned char > &): n/a

#### `fs::path makeTmpFile(const std::string &name, const std::string &content)`
- Source: `tests/ingestion/test_ingestion_resilience.cpp`:38
- Brief: n/a
- Parameters:
  - `name` (const std::string &): n/a
  - `content` (const std::string &): n/a

### test_ingestion_schema_validation.cpp

#### `TEST(ApiConnectorSchemaTest, ValidatorRejectsInvalidDocs)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:552
- Brief: n/a
- Parameters:
  - `<unnamed>` (ApiConnectorSchemaTest): n/a
  - `<unnamed>` (ValidatorRejectsInvalidDocs): n/a

#### `TEST(DocumentValidationResultTest, AddViolationSetsInvalid)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:85
- Brief: n/a
- Parameters:
  - `<unnamed>` (DocumentValidationResultTest): n/a
  - `<unnamed>` (AddViolationSetsInvalid): n/a

#### `TEST(DocumentValidationResultTest, DefaultIsValid)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:79
- Brief: n/a
- Parameters:
  - `<unnamed>` (DocumentValidationResultTest): n/a
  - `<unnamed>` (DefaultIsValid): n/a

#### `TEST(DocumentValidationResultTest, SummaryMultipleViolations)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:94
- Brief: n/a
- Parameters:
  - `<unnamed>` (DocumentValidationResultTest): n/a
  - `<unnamed>` (SummaryMultipleViolations): n/a

#### `TEST(IngestionManagerSchemaTest, GetSchemaConfigReturnsFalseWhenNotSet)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:106
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerSchemaTest): n/a
  - `<unnamed>` (GetSchemaConfigReturnsFalseWhenNotSet): n/a

#### `TEST(IngestionManagerSchemaTest, SchemaIsPerSource)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:138
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerSchemaTest): n/a
  - `<unnamed>` (SchemaIsPerSource): n/a

#### `TEST(IngestionManagerSchemaTest, SetAndGetSchemaConfig)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:112
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerSchemaTest): n/a
  - `<unnamed>` (SetAndGetSchemaConfig): n/a

#### `TEST(IngestionManagerSchemaTest, SetDisabledSchemaRemovesEntry)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:124
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerSchemaTest): n/a
  - `<unnamed>` (SetDisabledSchemaRemovesEntry): n/a

#### `TEST(SchemaConfigTest, DefaultIsDisabled)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:46
- Brief: n/a
- Parameters:
  - `<unnamed>` (SchemaConfigTest): n/a
  - `<unnamed>` (DefaultIsDisabled): n/a

#### `TEST(SchemaConfigTest, FieldRulesEnableSchema)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:69
- Brief: n/a
- Parameters:
  - `<unnamed>` (SchemaConfigTest): n/a
  - `<unnamed>` (FieldRulesEnableSchema): n/a

#### `TEST(SchemaConfigTest, MaxLengthEnablesSchema)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:57
- Brief: n/a
- Parameters:
  - `<unnamed>` (SchemaConfigTest): n/a
  - `<unnamed>` (MaxLengthEnablesSchema): n/a

#### `TEST(SchemaConfigTest, MinLengthEnablesSchema)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:51
- Brief: n/a
- Parameters:
  - `<unnamed>` (SchemaConfigTest): n/a
  - `<unnamed>` (MinLengthEnablesSchema): n/a

#### `TEST(SchemaConfigTest, PatternEnablesSchema)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:63
- Brief: n/a
- Parameters:
  - `<unnamed>` (SchemaConfigTest): n/a
  - `<unnamed>` (PatternEnablesSchema): n/a

#### `TEST(SchemaMetricsTest, SchemaViolationsExportedInPrometheus)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:703
- Brief: n/a
- Parameters:
  - `<unnamed>` (SchemaMetricsTest): n/a
  - `<unnamed>` (SchemaViolationsExportedInPrometheus): n/a

#### `TEST_F(FSIngesterSchemaTest, AllDocumentsPassWithNoValidator)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:174
- Brief: n/a
- Parameters:
  - `<unnamed>` (FSIngesterSchemaTest): n/a
  - `<unnamed>` (AllDocumentsPassWithNoValidator): n/a

#### `TEST_F(FSIngesterSchemaTest, DirectValidatorCallbackHookWorks)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:257
- Brief: n/a
- Parameters:
  - `<unnamed>` (FSIngesterSchemaTest): n/a
  - `<unnamed>` (DirectValidatorCallbackHookWorks): n/a

#### `TEST_F(FSIngesterSchemaTest, EmptyValidatorFunctionDoesNotRejectDocs)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:280
- Brief: n/a
- Parameters:
  - `<unnamed>` (FSIngesterSchemaTest): n/a
  - `<unnamed>` (EmptyValidatorFunctionDoesNotRejectDocs): n/a

#### `TEST_F(FSIngesterSchemaTest, MaxLengthRejectsLongDocument)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:211
- Brief: n/a
- Parameters:
  - `<unnamed>` (FSIngesterSchemaTest): n/a
  - `<unnamed>` (MaxLengthRejectsLongDocument): n/a

#### `TEST_F(FSIngesterSchemaTest, MinLengthRejectsShortDocument)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:190
- Brief: n/a
- Parameters:
  - `<unnamed>` (FSIngesterSchemaTest): n/a
  - `<unnamed>` (MinLengthRejectsShortDocument): n/a

#### `TEST_F(FSIngesterSchemaTest, ValidationFailureRecordsSchemaError)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:231
- Brief: n/a
- Parameters:
  - `<unnamed>` (FSIngesterSchemaTest): n/a
  - `<unnamed>` (ValidationFailureRecordsSchemaError): n/a

#### `TEST_F(IngestionBuilderSchemaTest, MultipleSourceSchemasAreIndependent)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:516
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderSchemaTest): n/a
  - `<unnamed>` (MultipleSourceSchemasAreIndependent): n/a

#### `TEST_F(IngestionBuilderSchemaTest, WithSchemaValidationPropagatedToBuild)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:493
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilderSchemaTest): n/a
  - `<unnamed>` (WithSchemaValidationPropagatedToBuild): n/a

#### `TEST_F(IngestionManagerSchemaE2ETest, FieldPatternRejection)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:453
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerSchemaE2ETest): n/a
  - `<unnamed>` (FieldPatternRejection): n/a

#### `TEST_F(IngestionManagerSchemaE2ETest, MinLengthSchemaRejectsShortDocs)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:332
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerSchemaE2ETest): n/a
  - `<unnamed>` (MinLengthSchemaRejectsShortDocs): n/a

#### `TEST_F(IngestionManagerSchemaE2ETest, NoSchemaAllDocsPass)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:316
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerSchemaE2ETest): n/a
  - `<unnamed>` (NoSchemaAllDocsPass): n/a

#### `TEST_F(IngestionManagerSchemaE2ETest, PatternSchemaRejectsNonMatchingDocs)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:352
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerSchemaE2ETest): n/a
  - `<unnamed>` (PatternSchemaRejectsNonMatchingDocs): n/a

#### `TEST_F(IngestionManagerSchemaE2ETest, RequiredJsonFieldRejection)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:372
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerSchemaE2ETest): n/a
  - `<unnamed>` (RequiredJsonFieldRejection): n/a

#### `TEST_F(IngestionManagerSchemaE2ETest, StringMaxLengthFieldRejection)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:431
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerSchemaE2ETest): n/a
  - `<unnamed>` (StringMaxLengthFieldRejection): n/a

#### `TEST_F(IngestionManagerSchemaE2ETest, StringMinLengthFieldRejection)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:407
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionManagerSchemaE2ETest): n/a
  - `<unnamed>` (StringMinLengthFieldRejection): n/a

#### `TEST_F(RejectInvalidFalseTest, RejectInvalidTrueStillFails)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:678
- Brief: n/a
- Parameters:
  - `<unnamed>` (RejectInvalidFalseTest): n/a
  - `<unnamed>` (RejectInvalidTrueStillFails): n/a

#### `TEST_F(RejectInvalidFalseTest, WarningOnlyDoesNotCountAsFailed)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:607
- Brief: n/a
- Parameters:
  - `<unnamed>` (RejectInvalidFalseTest): n/a
  - `<unnamed>` (WarningOnlyDoesNotCountAsFailed): n/a

#### `TEST_F(RejectInvalidFalseTest, WarningOnlyIncrementsSchemaViolationsMetric)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:658
- Brief: n/a
- Parameters:
  - `<unnamed>` (RejectInvalidFalseTest): n/a
  - `<unnamed>` (WarningOnlyIncrementsSchemaViolationsMetric): n/a

#### `TEST_F(RejectInvalidFalseTest, WarningOnlyRecordsInfoError)`
- Source: `tests/ingestion/test_ingestion_schema_validation.cpp`:629
- Brief: n/a
- Parameters:
  - `<unnamed>` (RejectInvalidFalseTest): n/a
  - `<unnamed>` (WarningOnlyRecordsInfoError): n/a

### test_ingestion_security.cpp

#### `TEST(FileSystemIngesterPathTraversalTest, AbsoluteTraversalPathRejected)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:80
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIngesterPathTraversalTest): n/a
  - `<unnamed>` (AbsoluteTraversalPathRejected): n/a

#### `TEST(FileSystemIngesterPathTraversalTest, RelativeSafePathAccepted)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:99
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIngesterPathTraversalTest): n/a
  - `<unnamed>` (RelativeSafePathAccepted): n/a

#### `TEST(FileSystemIngesterPathTraversalTest, SafePathAccepted)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:89
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIngesterPathTraversalTest): n/a
  - `<unnamed>` (SafePathAccepted): n/a

#### `TEST(FileSystemIngesterPathTraversalTest, TraversalPathRejectedByInitialize)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:71
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIngesterPathTraversalTest): n/a
  - `<unnamed>` (TraversalPathRejectedByInitialize): n/a

#### `TEST(FileSystemIngesterSymlinkTest, SymlinkOutsideBaseIsSkipped)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:119
- Brief: n/a
- Parameters:
  - `<unnamed>` (FileSystemIngesterSymlinkTest): n/a
  - `<unnamed>` (SymlinkOutsideBaseIsSkipped): n/a

#### `TEST(IsPathTraversalSafeTest, AbsolutePathWithoutTraversalIsSafe)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:30
- Brief: n/a
- Parameters:
  - `<unnamed>` (IsPathTraversalSafeTest): n/a
  - `<unnamed>` (AbsolutePathWithoutTraversalIsSafe): n/a

#### `TEST(IsPathTraversalSafeTest, DoubleDotComponentRejected)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:42
- Brief: n/a
- Parameters:
  - `<unnamed>` (IsPathTraversalSafeTest): n/a
  - `<unnamed>` (DoubleDotComponentRejected): n/a

#### `TEST(IsPathTraversalSafeTest, EmbeddedDoubleDotRejected)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:50
- Brief: n/a
- Parameters:
  - `<unnamed>` (IsPathTraversalSafeTest): n/a
  - `<unnamed>` (EmbeddedDoubleDotRejected): n/a

#### `TEST(IsPathTraversalSafeTest, EmptyPathIsSafe)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:26
- Brief: n/a
- Parameters:
  - `<unnamed>` (IsPathTraversalSafeTest): n/a
  - `<unnamed>` (EmptyPathIsSafe): n/a

#### `TEST(IsPathTraversalSafeTest, RelativePathWithoutTraversalIsSafe)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:36
- Brief: n/a
- Parameters:
  - `<unnamed>` (IsPathTraversalSafeTest): n/a
  - `<unnamed>` (RelativePathWithoutTraversalIsSafe): n/a

#### `TEST(IsPathTraversalSafeTest, SingleDotComponentIsSafe)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:55
- Brief: n/a
- Parameters:
  - `<unnamed>` (IsPathTraversalSafeTest): n/a
  - `<unnamed>` (SingleDotComponentIsSafe): n/a

#### `TEST(IsPathTraversalSafeTest, WindowsStylePathWithTraversalRejected)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:62
- Brief: n/a
- Parameters:
  - `<unnamed>` (IsPathTraversalSafeTest): n/a
  - `<unnamed>` (WindowsStylePathWithTraversalRejected): n/a

#### `TEST(SanitizeOptionsTest, ApiKeyIsRedacted)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:187
- Brief: n/a
- Parameters:
  - `<unnamed>` (SanitizeOptionsTest): n/a
  - `<unnamed>` (ApiKeyIsRedacted): n/a

#### `TEST(SanitizeOptionsTest, EmptyMapReturnedUnchanged)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:167
- Brief: n/a
- Parameters:
  - `<unnamed>` (SanitizeOptionsTest): n/a
  - `<unnamed>` (EmptyMapReturnedUnchanged): n/a

#### `TEST(SanitizeOptionsTest, EmptyValueNotRedacted)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:227
- Brief: n/a
- Parameters:
  - `<unnamed>` (SanitizeOptionsTest): n/a
  - `<unnamed>` (EmptyValueNotRedacted): n/a

#### `TEST(SanitizeOptionsTest, MixedMapRedactsOnlySensitiveKeys)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:250
- Brief: n/a
- Parameters:
  - `<unnamed>` (SanitizeOptionsTest): n/a
  - `<unnamed>` (MixedMapRedactsOnlySensitiveKeys): n/a

#### `TEST(SanitizeOptionsTest, NonSensitiveKeysPassThrough)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:173
- Brief: n/a
- Parameters:
  - `<unnamed>` (SanitizeOptionsTest): n/a
  - `<unnamed>` (NonSensitiveKeysPassThrough): n/a

#### `TEST(SanitizeOptionsTest, OAuthSecretsAreRedacted)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:199
- Brief: n/a
- Parameters:
  - `<unnamed>` (SanitizeOptionsTest): n/a
  - `<unnamed>` (OAuthSecretsAreRedacted): n/a

#### `TEST(SanitizeOptionsTest, OriginalMapIsUnmodified)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:243
- Brief: n/a
- Parameters:
  - `<unnamed>` (SanitizeOptionsTest): n/a
  - `<unnamed>` (OriginalMapIsUnmodified): n/a

#### `TEST(SanitizeOptionsTest, PasswordAndSecretAreRedacted)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:211
- Brief: n/a
- Parameters:
  - `<unnamed>` (SanitizeOptionsTest): n/a
  - `<unnamed>` (PasswordAndSecretAreRedacted): n/a

#### `TEST(SanitizeOptionsTest, TokenIsRedacted)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:193
- Brief: n/a
- Parameters:
  - `<unnamed>` (SanitizeOptionsTest): n/a
  - `<unnamed>` (TokenIsRedacted): n/a

#### `TEST(SanitizeOptionsTest, WhitespaceOnlyValueIsRedacted)`
- Source: `tests/ingestion/test_ingestion_security.cpp`:235
- Brief: n/a
- Parameters:
  - `<unnamed>` (SanitizeOptionsTest): n/a
  - `<unnamed>` (WhitespaceOnlyValueIsRedacted): n/a

### test_ingestion_web_crawler.cpp

#### `TEST(WebCrawlerConnectorTest, BuilderRegistersSource)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:486
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (BuilderRegistersSource): n/a

#### `TEST(WebCrawlerConnectorTest, DepthZeroDoesNotFollowLinks)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:180
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (DepthZeroDoesNotFollowLinks): n/a

#### `TEST(WebCrawlerConnectorTest, DuplicateLinksAreNotCrawledTwice)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:523
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (DuplicateLinksAreNotCrawledTwice): n/a

#### `TEST(WebCrawlerConnectorTest, EmptyBodyDoesNotCountAsDocument)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:444
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (EmptyBodyDoesNotCountAsDocument): n/a

#### `TEST(WebCrawlerConnectorTest, GetDocumentCountAlwaysZero)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:92
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (GetDocumentCountAlwaysZero): n/a

#### `TEST(WebCrawlerConnectorTest, HtmlTagsAreStripped)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:201
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (HtmlTagsAreStripped): n/a

#### `TEST(WebCrawlerConnectorTest, Http404IsRecordedAsFailure)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:407
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (Http404IsRecordedAsFailure): n/a

#### `TEST(WebCrawlerConnectorTest, Http500IsRecordedAsFailureAfterRetries)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:422
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (Http500IsRecordedAsFailureAfterRetries): n/a

#### `TEST(WebCrawlerConnectorTest, HttpsSchemeIsAccepted)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:600
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (HttpsSchemeIsAccepted): n/a

#### `TEST(WebCrawlerConnectorTest, IngestFollowsLinksWithinMaxDepth)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:148
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (IngestFollowsLinksWithinMaxDepth): n/a

#### `TEST(WebCrawlerConnectorTest, IngestSinglePage)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:133
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (IngestSinglePage): n/a

#### `TEST(WebCrawlerConnectorTest, InitializeEmptyUrl)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:86
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (InitializeEmptyUrl): n/a

#### `TEST(WebCrawlerConnectorTest, InitializeValidConfig)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:74
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (InitializeValidConfig): n/a

#### `TEST(WebCrawlerConnectorTest, InitializeWrongType)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:79
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (InitializeWrongType): n/a

#### `TEST(WebCrawlerConnectorTest, IsAvailableWhenSeedFails)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:120
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (IsAvailableWhenSeedFails): n/a

#### `TEST(WebCrawlerConnectorTest, IsAvailableWhenSeedReturns200)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:102
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (IsAvailableWhenSeedReturns200): n/a

#### `TEST(WebCrawlerConnectorTest, IsAvailableWhenSeedReturns404)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:111
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (IsAvailableWhenSeedReturns404): n/a

#### `TEST(WebCrawlerConnectorTest, MaxPagesLimitsOutput)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:165
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (MaxPagesLimitsOutput): n/a

#### `TEST(WebCrawlerConnectorTest, NonHttpLinksAreNotFollowed)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:571
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (NonHttpLinksAreNotFollowed): n/a

#### `TEST(WebCrawlerConnectorTest, ProgressCallbackIsInvoked)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:463
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (ProgressCallbackIsInvoked): n/a

#### `TEST(WebCrawlerConnectorTest, RejectsDataSchemeSeedUrl)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:566
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (RejectsDataSchemeSeedUrl): n/a

#### `TEST(WebCrawlerConnectorTest, RejectsFileSchemeSeedUrl)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:554
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (RejectsFileSchemeSeedUrl): n/a

#### `TEST(WebCrawlerConnectorTest, RejectsFtpSchemeSeedUrl)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:561
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (RejectsFtpSchemeSeedUrl): n/a

#### `TEST(WebCrawlerConnectorTest, RobotsDisabledAllowsAllPages)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:332
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (RobotsDisabledAllowsAllPages): n/a

#### `TEST(WebCrawlerConnectorTest, RobotsDisallowPreventsPageFetch)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:301
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (RobotsDisallowPreventsPageFetch): n/a

#### `TEST(WebCrawlerConnectorTest, SameDomainOffAllowsExternalLinks)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:380
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (SameDomainOffAllowsExternalLinks): n/a

#### `TEST(WebCrawlerConnectorTest, SameDomainOnlyBlocksExternalLinks)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:356
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (SameDomainOnlyBlocksExternalLinks): n/a

#### `TEST(WebCrawlerConnectorTest, ScriptAndStyleBlocksAreSkipped)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:216
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (ScriptAndStyleBlocksAreSkipped): n/a

#### `TEST(WebCrawlerConnectorTest, SitemapDisabledDoesNotFetchSitemapXml)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:278
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (SitemapDisabledDoesNotFetchSitemapXml): n/a

#### `TEST(WebCrawlerConnectorTest, SitemapIndexIsResolved)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:255
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (SitemapIndexIsResolved): n/a

#### `TEST(WebCrawlerConnectorTest, SitemapUrlsAreQueued)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:234
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (SitemapUrlsAreQueued): n/a

#### `TEST(WebCrawlerConnectorTest, SourceTypeLabelIsWebCrawler)`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:507
- Brief: n/a
- Parameters:
  - `<unnamed>` (WebCrawlerConnectorTest): n/a
  - `<unnamed>` (SourceTypeLabelIsWebCrawler): n/a

#### `SourceConfig makeConfig(const std::string &seed="http://example.com", std::unordered_map< std::string, std::string > opts={})`
- Source: `tests/ingestion/test_ingestion_web_crawler.cpp`:41
- Brief: n/a
- Parameters:
  - `seed` (const std::string &): n/a
  - `opts` (std::unordered_map< std::string, std::string >): n/a

### test_reindex_decision_engine.cpp

#### `TEST(ReindexDecisionEngineTest, EmbeddingMetadataJsonRoundTrip)`
- Source: `tests/ingestion/test_reindex_decision_engine.cpp`:235
- Brief: n/a
- Parameters:
  - `<unnamed>` (ReindexDecisionEngineTest): n/a
  - `<unnamed>` (EmbeddingMetadataJsonRoundTrip): n/a
- Details: TestJSON serialization round-trip for EmbeddingMetadata

#### `TEST(ReindexDecisionEngineTest, RINDEX_01_EmbeddingModelChange)`
- Source: `tests/ingestion/test_reindex_decision_engine.cpp`:20
- Brief: n/a
- Parameters:
  - `<unnamed>` (ReindexDecisionEngineTest): n/a
  - `<unnamed>` (RINDEX_01_EmbeddingModelChange): n/a
- Details: TestRINDEX-01: Embedding model ID change triggers reindex Example: Upgrade from all-minilm-l6-v2-0.9 to all-minilm-l6-v2-1.0

#### `TEST(ReindexDecisionEngineTest, RINDEX_02_EmbeddingDimensionChange)`
- Source: `tests/ingestion/test_reindex_decision_engine.cpp`:54
- Brief: n/a
- Parameters:
  - `<unnamed>` (ReindexDecisionEngineTest): n/a
  - `<unnamed>` (RINDEX_02_EmbeddingDimensionChange): n/a
- Details: TestRINDEX-02: Embedding dimension change triggers reindex Example: Upgrade from 384-dim to 1024-dim model

#### `TEST(ReindexDecisionEngineTest, RINDEX_03_ChunkingProfileChange)`
- Source: `tests/ingestion/test_reindex_decision_engine.cpp`:85
- Brief: n/a
- Parameters:
  - `<unnamed>` (ReindexDecisionEngineTest): n/a
  - `<unnamed>` (RINDEX_03_ChunkingProfileChange): n/a
- Details: TestRINDEX-03: Chunking profile change triggers reindex Example: Change from 256-byte chunks to 512-byte chunks

#### `TEST(ReindexDecisionEngineTest, RINDEX_04_SchemaMajorVersionChange)`
- Source: `tests/ingestion/test_reindex_decision_engine.cpp`:117
- Brief: n/a
- Parameters:
  - `<unnamed>` (ReindexDecisionEngineTest): n/a
  - `<unnamed>` (RINDEX_04_SchemaMajorVersionChange): n/a
- Details: TestRINDEX-04: Index schema major version change triggers reindex Example: Upgrade from schema 1.x to 2.0 (hybrid BM25+HNSW)

#### `TEST(ReindexDecisionEngineTest, RINDEX_05_NoChangeRequired)`
- Source: `tests/ingestion/test_reindex_decision_engine.cpp`:148
- Brief: n/a
- Parameters:
  - `<unnamed>` (ReindexDecisionEngineTest): n/a
  - `<unnamed>` (RINDEX_05_NoChangeRequired): n/a
- Details: TestRINDEX-05: No reindex needed when metadata unchanged

#### `TEST(ReindexDecisionEngineTest, RINDEX_06_EmbeddingOnlyAPI)`
- Source: `tests/ingestion/test_reindex_decision_engine.cpp`:175
- Brief: n/a
- Parameters:
  - `<unnamed>` (ReindexDecisionEngineTest): n/a
  - `<unnamed>` (RINDEX_06_EmbeddingOnlyAPI): n/a
- Details: TestRINDEX-06: Simplified embedding-only API detects model change

#### `TEST(ReindexDecisionEngineTest, RINDEX_07_ChunkingOnlyAPI)`
- Source: `tests/ingestion/test_reindex_decision_engine.cpp`:195
- Brief: n/a
- Parameters:
  - `<unnamed>` (ReindexDecisionEngineTest): n/a
  - `<unnamed>` (RINDEX_07_ChunkingOnlyAPI): n/a
- Details: TestRINDEX-07: Simplified chunking-only API detects profile change

#### `TEST(ReindexDecisionEngineTest, RINDEX_08_SchemaOnlyAPI)`
- Source: `tests/ingestion/test_reindex_decision_engine.cpp`:213
- Brief: n/a
- Parameters:
  - `<unnamed>` (ReindexDecisionEngineTest): n/a
  - `<unnamed>` (RINDEX_08_SchemaOnlyAPI): n/a
- Details: TestRINDEX-08: Simplified schema-only API detects version change

#### `TEST(ReindexDecisionEngineTest, SchemaMajorVersionExtraction)`
- Source: `tests/ingestion/test_reindex_decision_engine.cpp`:255
- Brief: n/a
- Parameters:
  - `<unnamed>` (ReindexDecisionEngineTest): n/a
  - `<unnamed>` (SchemaMajorVersionExtraction): n/a
- Details: TestIndexSchema::major_version() correctly extracts version

### themis::bench::inrg

#### `void BM_INRG01_SingleWriteThroughput(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_release_gates.cpp`:181
- Brief: INRG-01: MockWal::write() — single in-memory WAL row write. GATE-INRG-01: ≥ 500k writes/s.
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_INRG02_BatchCommit(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_release_gates.cpp`:207
- Brief: INRG-02: commitBatch() for 100 rows. UseRealTime() because this involves heap allocation. GATE-INRG-02: p99 ≤ 5 ms.
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_INRG03_SchemaValidation(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_release_gates.cpp`:235
- Brief: INRG-03: validateIngestRow() per-row schema check. GATE-INRG-03: p99 ≤ 100 µs.
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_INRG04_BufferOccupancyCheck(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_release_gates.cpp`:257
- Brief: INRG-04: IngestBuffer::isFull() — atomic load + compare. GATE-INRG-04: p99 ≤ 10 µs.
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_INRG05_BackPressureSignal(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_release_gates.cpp`:281
- Brief: INRG-05: sendBackPressureSignal() — immediate signal generation. GATE-INRG-05: p99 ≤ 50 µs.
- Parameters:
  - `state` (benchmark::State &): n/a

#### `void BM_INRG06_QuotaCheck(benchmark::State &state)`
- Source: `benchmarks/ingestion/bench_ingestion_release_gates.cpp`:305
- Brief: INRG-06: IngestQuota::check() — atomic load + compare. GATE-INRG-06: p99 ≤ 50 µs.
- Parameters:
  - `state` (benchmark::State &): n/a

#### `Repetitions(kRepetitions) -> ReportAggregatesOnly(true)`
- Source: `benchmarks/ingestion/bench_ingestion_release_gates.cpp`:195
- Brief: n/a
- Parameters:
  - `<unnamed>` (kRepetitions): n/a

#### `UseRealTime() -> Repetitions(kRepetitions) ->ReportAggregatesOnly(true)`
- Source: `benchmarks/ingestion/bench_ingestion_release_gates.cpp`:223
- Brief: n/a
- Parameters: none

#### `std::string commitBatch(const std::vector< IngestRow > &rows)`
- Source: `benchmarks/ingestion/bench_ingestion_release_gates.cpp`:114
- Brief: n/a
- Parameters:
  - `rows` (const std::vector< IngestRow > &): n/a

#### `IngestRow makeRow(std::uint64_t key) noexcept`
- Source: `benchmarks/ingestion/bench_ingestion_release_gates.cpp`:84
- Brief: n/a
- Parameters:
  - `key` (std::uint64_t): n/a

#### `IngestionErrorCode sendBackPressureSignal(IngestBuffer &buf) noexcept`
- Source: `benchmarks/ingestion/bench_ingestion_release_gates.cpp`:150
- Brief: n/a
- Parameters:
  - `buf` (IngestBuffer &): n/a

#### `bool validateIngestRow(const IngestRow &r) noexcept`
- Source: `benchmarks/ingestion/bench_ingestion_release_gates.cpp`:125
- Brief: n/a
- Parameters:
  - `r` (const IngestRow &): n/a

### themis::bench::inrg::IngestBuffer

#### `bool isFull(std::size_t n=1) const noexcept`
- Source: `benchmarks/ingestion/bench_ingestion_release_gates.cpp`:137
- Brief: n/a
- Parameters:
  - `n` (std::size_t): n/a

#### `void push(std::size_t n=1) noexcept`
- Source: `benchmarks/ingestion/bench_ingestion_release_gates.cpp`:141
- Brief: n/a
- Parameters:
  - `n` (std::size_t): n/a

### themis::bench::inrg::IngestQuota

#### `IngestionErrorCode check(std::uint64_t n) noexcept`
- Source: `benchmarks/ingestion/bench_ingestion_release_gates.cpp`:164
- Brief: n/a
- Parameters:
  - `n` (std::uint64_t): n/a

### themis::bench::inrg::MockWal

#### `void write(const IngestRow &row) noexcept`
- Source: `benchmarks/ingestion/bench_ingestion_release_gates.cpp`:102
- Brief: n/a
- Parameters:
  - `row` (const IngestRow &): n/a

### themis::ingestion

#### `TEST(ErrorContractPhase3, ING3C01_TransientErrorClassification)`
- Source: `tests/ingestion/test_ingestion_error_contract_focused.cpp`:38
- Brief: n/a
- Parameters:
  - `<unnamed>` (ErrorContractPhase3): n/a
  - `<unnamed>` (ING3C01_TransientErrorClassification): n/a
- Details: TestING3C-01: Transient errors are correctly classified Verifies that network timeouts, temporary failures, and resource constraints are classified as transient.

#### `TEST(ErrorContractPhase3, ING3C02_PermanentErrorClassification)`
- Source: `tests/ingestion/test_ingestion_error_contract_focused.cpp`:66
- Brief: n/a
- Parameters:
  - `<unnamed>` (ErrorContractPhase3): n/a
  - `<unnamed>` (ING3C02_PermanentErrorClassification): n/a
- Details: TestING3C-02: Permanent errors are correctly classified Verifies that validation errors, configuration errors, and authentication failures are classified as permanent.

#### `TEST(ErrorContractPhase3, ING3C03_ResourceExhaustionClassification)`
- Source: `tests/ingestion/test_ingestion_error_contract_focused.cpp`:97
- Brief: n/a
- Parameters:
  - `<unnamed>` (ErrorContractPhase3): n/a
  - `<unnamed>` (ING3C03_ResourceExhaustionClassification): n/a
- Details: TestING3C-03: Resource exhaustion errors are correctly classified Verifies that memory, disk, and pool exhaustion errors are properly categorized for resource-specific handling.

#### `TEST(ErrorContractPhase3, ING3C04_BackpressureErrorClassification)`
- Source: `tests/ingestion/test_ingestion_error_contract_focused.cpp`:114
- Brief: n/a
- Parameters:
  - `<unnamed>` (ErrorContractPhase3): n/a
  - `<unnamed>` (ING3C04_BackpressureErrorClassification): n/a
- Details: TestING3C-04: Backpressure errors are correctly classified Verifies that backpressure-inducing errors (saturation, throttling, rate limiting) are properly marked for flow control decisions.

#### `TEST(ErrorContractPhase3, ING3C05_ErrorContextBasicSerialization)`
- Source: `tests/ingestion/test_ingestion_error_contract_focused.cpp`:135
- Brief: n/a
- Parameters:
  - `<unnamed>` (ErrorContractPhase3): n/a
  - `<unnamed>` (ING3C05_ErrorContextBasicSerialization): n/a
- Details: TestING3C-05: ErrorContext basic serialization to JSON Verifies that ErrorContext can be serialized to valid JSON with all core fields.

#### `TEST(ErrorContractPhase3, ING3C06_ErrorContextNestedErrors)`
- Source: `tests/ingestion/test_ingestion_error_contract_focused.cpp`:166
- Brief: n/a
- Parameters:
  - `<unnamed>` (ErrorContractPhase3): n/a
  - `<unnamed>` (ING3C06_ErrorContextNestedErrors): n/a
- Details: TestING3C-06: ErrorContext with nested errors Verifies that ErrorContext supports nested error contexts for error chaining and root cause analysis.

#### `TEST(ErrorContractPhase3, ING3C07_ErrorMessageLookup)`
- Source: `tests/ingestion/test_ingestion_error_contract_focused.cpp`:196
- Brief: n/a
- Parameters:
  - `<unnamed>` (ErrorContractPhase3): n/a
  - `<unnamed>` (ING3C07_ErrorMessageLookup): n/a
- Details: TestING3C-07: Error message lookup for all error codes Verifies that getErrorMessage() returns meaningful messages for all error codes, with no empty or truncated messages.

#### `TEST(ErrorContractPhase3, ING3C08_ErrorClassificationConsistency)`
- Source: `tests/ingestion/test_ingestion_error_contract_focused.cpp`:224
- Brief: n/a
- Parameters:
  - `<unnamed>` (ErrorContractPhase3): n/a
  - `<unnamed>` (ING3C08_ErrorClassificationConsistency): n/a
- Details: TestING3C-08: Error classification consistency Verifies that error classification results are consistent: Transient ∩ Permanent = ∅ (mutually exclusive) ResourceExhaustion ⊆ Backpressure (resource exhaustion implies backpressure)

#### `TEST(ErrorContractPhase3, ING3C09_FailClosedPolicy)`
- Source: `tests/ingestion/test_ingestion_error_contract_focused.cpp`:268
- Brief: n/a
- Parameters:
  - `<unnamed>` (ErrorContractPhase3): n/a
  - `<unnamed>` (ING3C09_FailClosedPolicy): n/a
- Details: TestING3C-09: Fail-closed escape valve policy Verifies that fail-closed policy (CLOSE_ON_DEGRADATION) prevents degraded operation and raises alert.

#### `TEST(ErrorContractPhase3, ING3C10_FailOpenPolicy)`
- Source: `tests/ingestion/test_ingestion_error_contract_focused.cpp`:285
- Brief: n/a
- Parameters:
  - `<unnamed>` (ErrorContractPhase3): n/a
  - `<unnamed>` (ING3C10_FailOpenPolicy): n/a
- Details: TestING3C-10: Fail-open escape valve policy Verifies that fail-open policy (CONTINUE_WITH_DEGRADATION) allows operation to continue despite errors.

#### `TEST(ErrorContractPhase3, ING3C11_DeferPolicy)`
- Source: `tests/ingestion/test_ingestion_error_contract_focused.cpp`:300
- Brief: n/a
- Parameters:
  - `<unnamed>` (ErrorContractPhase3): n/a
  - `<unnamed>` (ING3C11_DeferPolicy): n/a
- Details: TestING3C-11: Defer escape valve policy Verifies that defer policy (DEFER_WITH_RETRY_ACCUMULATION) queues operations for later retry.

#### `TEST(ErrorContractPhase3, ING3C12_FailSafeContractSpecification)`
- Source: `tests/ingestion/test_ingestion_error_contract_focused.cpp`:316
- Brief: n/a
- Parameters:
  - `<unnamed>` (ErrorContractPhase3): n/a
  - `<unnamed>` (ING3C12_FailSafeContractSpecification): n/a
- Details: TestING3C-12: Fail-safe contract specification Verifies that FailSafeContract properly specifies component contract requirements for different failure scenarios.

#### `TEST(ErrorContractPhase3, ING3C13_DiagnosticEmitterListeners)`
- Source: `tests/ingestion/test_ingestion_error_contract_focused.cpp`:339
- Brief: n/a
- Parameters:
  - `<unnamed>` (ErrorContractPhase3): n/a
  - `<unnamed>` (ING3C13_DiagnosticEmitterListeners): n/a
- Details: TestING3C-13: Diagnostic emitter listener registration and invocation Verifies that listeners are properly invoked when incidents are emitted, and multiple listeners can be registered independently.

#### `TEST(ErrorContractPhase3, ING3C14_IncidentCategorization)`
- Source: `tests/ingestion/test_ingestion_error_contract_focused.cpp`:381
- Brief: n/a
- Parameters:
  - `<unnamed>` (ErrorContractPhase3): n/a
  - `<unnamed>` (ING3C14_IncidentCategorization): n/a
- Details: TestING3C-14: Diagnostic incident categorization from errors Verifies that errors are correctly categorized into incident types and mapped to appropriate severity levels.

#### `TEST(ErrorContractPhase3, ING3C15_IncidentTracking)`
- Source: `tests/ingestion/test_ingestion_error_contract_focused.cpp`:409
- Brief: n/a
- Parameters:
  - `<unnamed>` (ErrorContractPhase3): n/a
  - `<unnamed>` (ING3C15_IncidentTracking): n/a
- Details: TestING3C-15: Diagnostic incident tracking and counters Verifies that the emitter tracks incident counts per category and provides aggregate statistics.

#### `TEST(ErrorContractPhase3, ING3C16_IncidentSerialization)`
- Source: `tests/ingestion/test_ingestion_error_contract_focused.cpp`:441
- Brief: n/a
- Parameters:
  - `<unnamed>` (ErrorContractPhase3): n/a
  - `<unnamed>` (ING3C16_IncidentSerialization): n/a
- Details: TestING3C-16: Diagnostic incident JSON serialization Verifies that incidents can be serialized to JSON for logging, streaming to monitoring systems, and audit trails.

#### `DeonticCategory deonticCategoryFromString(const std::string &s)`
- Source: `include/ingestion/deontic_extractor.h`:65
- Brief: Parse a string into a DeonticCategory (case-insensitive).
- Parameters:
  - `s` (const std::string &): n/a

#### `std::string deonticCategoryToString(DeonticCategory c)`
- Source: `include/ingestion/deontic_extractor.h`:51
- Brief: Convert a DeonticCategory to its string representation.
- Parameters:
  - `c` (DeonticCategory): n/a

#### `BinaryMimeType detectBinaryMimeType(const std::string &raw)`
- Source: `src/ingestion/filesystem_ingester.cpp`:42
- Brief: Detect the binary MIME type of a buffer via magic-byte inspection.
- Parameters:
  - `raw` (const std::string &): Input parameter.
- Return: Detected type or BinaryMimeType::UNKNOWN
- Details: ------------------------------------------------------------------------ MIME type detection (free function – implementation) ------------------------------------------------------------------------ Reads the first 8 bytes of the provided raw buffer and identifies known binary formats: PDF: starts with PDF DOCX: starts with the ZIP magic PK 0x03 0x04 and contains the OOXML content-type marker in the first 512 bytes raw First bytes of the file (minimum 4 bytes required; fewer bytes always return BinaryMimeType::UNKNOWN) Detected type or BinaryMimeType::UNKNOWN raw Input parameter. Return value. Calls: size(), substr(), std::min(), size_t(), find().

#### `std::string getErrorMessage(IngestionErrorCode code)`
- Source: `src/ingestion/ingestion_error_contract.cpp`:231
- Brief: Get human-readable error message for a code.
- Parameters:
  - `code` (IngestionErrorCode): Input parameter.
- Return: Descriptive message
- Details: Get Error Message. code Error code Descriptive message code Input parameter. Return value. Calls: std::to_string().

#### `HttpResponse getWithRetry(const std::string &url, const std::string &auth_token, const RetryConfig &retry_cfg, IngestionStats &stats, const std::function< HttpResponse(const std::string &, const std::string &, int)> &http_get)`
- Source: `src/ingestion/huggingface_connector.cpp`:144
- Brief: n/a
- Parameters:
  - `url` (const std::string &): n/a
  - `auth_token` (const std::string &): n/a
  - `retry_cfg` (const RetryConfig &): n/a
  - `stats` (IngestionStats &): n/a
  - `http_get` (const std::function< HttpResponse(const std::string &, const std::string &, int)> &): n/a

#### `bool isBackOffCode(IngestionErrorCode code) noexcept`
- Source: `include/ingestion/ingestion_api_contract.h`:155
- Brief: Returns true for errors that indicate the producer should retry later.
- Parameters:
  - `code` (IngestionErrorCode): n/a

#### `bool isBackpressureError(IngestionErrorCode code)`
- Source: `src/ingestion/ingestion_error_contract.cpp`:199
- Brief: Check if an error requires backpressure / flow control.
- Parameters:
  - `code` (IngestionErrorCode): Input parameter.
- Return: true if the error indicates backpressure
- Details: Is Backpressure Error. Backpressure errors indicate that the component cannot accept more work and should temporarily reduce input rate. code Error code to classify true if the error indicates backpressure code Input parameter. True when the operation succeeds. Implements isBackpressureError without additional internal calls.

#### `bool isConverterSafe(const std::string &converter)`
- Source: `src/ingestion/filesystem_ingester.cpp`:78
- Brief: Check whether a converter program name/path is safe to use in a shell command.
- Parameters:
  - `converter` (const std::string &): Input parameter.
- Return: true if safe to pass to popen(); false if dangerous characters found
- Details: ------------------------------------------------------------------------ Converter path safety validation (free function – implementation) ------------------------------------------------------------------------ Rejects any value that contains shell metacharacters (\|, ;, &, $, <, >, ` , !, newlines, or NUL) that could enable command injection through the popen() call used to invoke external converters. An empty string returns true because an empty converter path means conversion is disabled (the file is silently skipped without spawning any process). converter Converter name or path as stored in BinaryConverter true if safe to pass to popen(); false if dangerous characters found converter Input parameter. True when the operation succeeds. Calls: empty().

#### `bool isPathTraversalSafe(const std::string &path)`
- Source: `src/ingestion/filesystem_ingester.cpp`:100
- Brief: Check whether a filesystem path is free of directory-traversal sequences.
- Parameters:
  - `path` (const std::string &): Input parameter.
- Return: true if no .. component is present; false if traversal detected
- Details: ------------------------------------------------------------------------ Path traversal safety validation (free function – implementation) ------------------------------------------------------------------------ Iterates the path components and returns false if any component equals ... This prevents a malicious or misconfigured SourceConfig::location from being used to escape an intended base directory (e.g. "../../etc/passwd"). An empty path returns true (no traversal sequence present; the caller is responsible for checking existence / accessibility separately). path Filesystem path to validate (absolute or relative) true if no .. component is present; false if traversal detected path Input parameter. True when the operation succeeds. Calls: empty(), fs::path().

#### `bool isPermanentError(IngestionErrorCode code)`
- Source: `src/ingestion/ingestion_error_contract.cpp`:80
- Brief: Check if an error is permanent (unsafe to retry).
- Parameters:
  - `code` (IngestionErrorCode): Input parameter.
- Return: true if the error is permanent
- Details: Is Permanent Error. Permanent errors include schema violations, authentication failures, and invalid configuration. Retrying will fail with the same error. code Error code to classify true if the error is permanent code Input parameter. True when the operation succeeds. Implements isPermanentError without additional internal calls.

#### `bool isPermanentRejection(IngestionErrorCode code) noexcept`
- Source: `include/ingestion/ingestion_api_contract.h`:163
- Brief: Returns true for errors that indicate a permanent rejection (no retry).
- Parameters:
  - `code` (IngestionErrorCode): n/a

#### `bool isResourceExhaustionError(IngestionErrorCode code)`
- Source: `src/ingestion/ingestion_error_contract.cpp`:165
- Brief: Check if an error is due to resource exhaustion.
- Parameters:
  - `code` (IngestionErrorCode): Input parameter.
- Return: true if the error is resource-related
- Details: Is Resource Exhaustion Error. Resource exhaustion errors include queue saturation, memory limits, and connection pool exhaustion. code Error code to classify true if the error is resource-related code Input parameter. True when the operation succeeds. Implements isResourceExhaustionError without additional internal calls.

#### `bool isStrongAck(DurabilityLevel level) noexcept`
- Source: `include/ingestion/ingestion_api_contract.h`:211
- Brief: Returns true when a durability level satisfies the strong-ack contract.
- Parameters:
  - `level` (DurabilityLevel): n/a

#### `bool isTransientError(IngestionErrorCode code)`
- Source: `src/ingestion/ingestion_error_contract.cpp`:25
- Brief: Check if an error is transient (safe to retry).
- Parameters:
  - `code` (IngestionErrorCode): Input parameter.
- Return: true if the error is transient
- Details: Is Transient Error. Transient errors include network timeouts, temporary resource exhaustion, and temporary service unavailability. Retrying may succeed. code Error code to classify true if the error is transient code Input parameter. True when the operation succeeds. Implements isTransientError without additional internal calls.

#### `bool isValidVectorWriteContext(const VectorWriteContext &context)`
- Source: `src/ingestion/ingestion_sinks.cpp`:103
- Brief: Validate the operation-level tenant and collection components.
- Parameters:
  - `context` (const VectorWriteContext &): Ownership context supplied by the ingestion host.
- Return: True when both components satisfy the persisted TVOWN schema bounds.
- Details: context Ownership context supplied by the ingestion host. True when both components satisfy the persisted TVOWN schema bounds. This validates structure only; it does not authenticate the caller.

#### `RateLimitInfo parseRateLimitHeaders(const std::map< std::string, std::string > &response_headers)`
- Source: `src/ingestion/adaptive_rate_limiter.cpp`:22
- Brief: Parse rate limit information from HTTP response headers.
- Parameters:
  - `response_headers` (const std::map< std::string, std::string > &): Map of header name -> value pairs
- Return: RateLimitInfo with is_rate_limited set based on headers found
- Details: Attempts to parse common rate limit header formats: RateLimit-Limit, RateLimit-Remaining, RateLimit-Reset (standard) X-RateLimit-Limit, X-RateLimit-Remaining, X-RateLimit-Reset (GitHub, etc.) Retry-After (standard; may be seconds or HTTP-date) response_headers Map of header name -> value pairs RateLimitInfo with is_rate_limited set based on headers found

#### `std::unordered_map< std::string, std::string > sanitizeOptions(const std::unordered_map< std::string, std::string > &options)`
- Source: `include/ingestion/ingestion_manager.h`:257
- Brief: Return a copy of an options map with sensitive values redacted.
- Parameters:
  - `options` (const std::unordered_map< std::string, std::string > &): Source options map (as stored in SourceConfig::options)
- Return: Copy of the map with sensitive values masked
- Details: Keys whose names suggest they contain authentication credentials (api_key, token, oauth_client_secret, oauth_access_token, oauth_refresh_token, password, secret, client_secret, credentials, auth_token) have their values replaced with "***". All other key-value pairs are copied unchanged. Use this helper whenever an options map is included in log messages or error details to prevent accidental credential exposure in log output. options Source options map (as stored in SourceConfig::options) Copy of the map with sensitive values masked

#### `themis::utils::RetryExhaustionReason toRetryExhaustionReason(IngestionErrorCode code, bool retries_exhausted) noexcept`
- Source: `include/ingestion/ingestion_api_contract.h`:186
- Brief: Map ingestion outcomes to canonical retry-exhaustion reasons.
- Parameters:
  - `code` (IngestionErrorCode): n/a
  - `retries_exhausted` (bool): n/a

#### `themis::utils::RetryTimeoutSource toRetryTimeoutSource(IngestionErrorCode code) noexcept`
- Source: `include/ingestion/ingestion_api_contract.h`:171
- Brief: Map ingestion failures to canonical timeout-source taxonomy.
- Parameters:
  - `code` (IngestionErrorCode): n/a

### themis::ingestion::AdaptiveRateLimiter

#### `AdaptiveRateLimiter(const AdaptiveRateLimiter &)=delete`
- Source: `include/ingestion/adaptive_rate_limiter.h`:206
- Brief: n/a
- Parameters:
  - `<unnamed>` (const AdaptiveRateLimiter &): n/a

#### `AdaptiveRateLimiter(const std::string &connector_name, const AdaptiveRateLimiterConfig &config={})`
- Source: `include/ingestion/adaptive_rate_limiter.h`:198
- Brief: Construct a rate limiter for a specific connector/API.
- Parameters:
  - `connector_name` (const std::string &): Name of the connector (for logging/debugging)
  - `config` (const AdaptiveRateLimiterConfig &): Rate limiting configuration
- Details: connector_name Name of the connector (for logging/debugging) config Rate limiting configuration

#### `void acquireToken()`
- Source: `include/ingestion/adaptive_rate_limiter.h`:228
- Brief: Acquire a token (blocks indefinitely until available).
- Parameters: none
- Details: Useful for simple cases where blocking is acceptable.

#### `void adjustRateLimit(const RateLimitInfo &info)`
- Source: `include/ingestion/adaptive_rate_limiter.h`:330
- Brief: Adjust rate limit based on API feedback.
- Parameters:
  - `info` (const RateLimitInfo &): Input parameter.
- Details: Adjust Rate Limit. info Input parameter. Calls: std::max().

#### `AdaptiveRateLimiterConfig getConfig() const`
- Source: `include/ingestion/adaptive_rate_limiter.h`:291
- Brief: Get the current configuration.
- Parameters: none

#### `const std::string & getConnectorName() const`
- Source: `include/ingestion/adaptive_rate_limiter.h`:278
- Brief: Get the connector name.
- Parameters: none

#### `double getRateLimit() const`
- Source: `include/ingestion/adaptive_rate_limiter.h`:266
- Brief: Get the current rate limit.
- Parameters: none

#### `Stats getStats() const`
- Source: `include/ingestion/adaptive_rate_limiter.h`:253
- Brief: Get current rate limiter statistics.
- Parameters: none

#### `AdaptiveRateLimiter & operator=(const AdaptiveRateLimiter &)=delete`
- Source: `include/ingestion/adaptive_rate_limiter.h`:207
- Brief: n/a
- Parameters:
  - `<unnamed>` (const AdaptiveRateLimiter &): n/a

#### `void recordResponse(int http_status_code, const std::map< std::string, std::string > &response_headers={})`
- Source: `include/ingestion/adaptive_rate_limiter.h`:245
- Brief: Record an HTTP response for feedback-based rate adjustment.
- Parameters:
  - `http_status_code` (int): HTTP status code (200, 429, 503, etc.)
  - `response_headers` (const std::map< std::string, std::string > &): Response headers (used to parse rate limit info)
- Details: Parses rate limit headers from the response and adjusts the current rate limit accordingly. Call after each HTTP request. http_status_code HTTP status code (200, 429, 503, etc.) response_headers Response headers (used to parse rate limit info)

#### `void refillTokens()`
- Source: `include/ingestion/adaptive_rate_limiter.h`:315
- Brief: Refill token bucket based on elapsed time.
- Parameters: none
- Details: Refill Tokens. Called internally by tryAcquireToken. Calls: std::chrono::steady_clock::now(), count(), std::min().

#### `void resetToInitial()`
- Source: `include/ingestion/adaptive_rate_limiter.h`:273
- Brief: Reset to initial rate limit and clear failure history.
- Parameters: none
- Details: Reset To Initial. Call this to recover from temporary overload conditions. Calls: lock(), Stats(), std::chrono::steady_clock::now().

#### `void setConfig(const AdaptiveRateLimiterConfig &new_config)`
- Source: `include/ingestion/adaptive_rate_limiter.h`:283
- Brief: Set the configuration (takes effect on next token acquisition).
- Parameters:
  - `new_config` (const AdaptiveRateLimiterConfig &): n/a

#### `void setRateLimit(double requests_per_sec)`
- Source: `include/ingestion/adaptive_rate_limiter.h`:261
- Brief: Manually set the rate limit (overrides adaptive adjustment).
- Parameters:
  - `requests_per_sec` (double): Input parameter.
- Details: Set Rate Limit. Useful for explicit configuration or recovery from cascading failures. requests_per_sec New rate limit (will be clamped to min/max) requests_per_sec Input parameter. Calls: lock(), std::clamp().

#### `bool tryAcquireToken(bool allow_wait=false)`
- Source: `include/ingestion/adaptive_rate_limiter.h`:221
- Brief: Attempt to acquire a request token.
- Parameters:
  - `allow_wait` (bool): Input parameter.
- Return: true if token acquired; false if rate-limited and not waiting
- Details: Try Acquire Token. Uses a token bucket algorithm to enforce the current rate limit. If allow_wait is true, blocks until a token is available. If allow_wait is false, returns immediately. allow_wait If true, block until token available; if false, return immediately true if token acquired; false if rate-limited and not waiting allow_wait Input parameter. True when the operation succeeds. Calls: lock(), refillTokens(), wait_duration(), std::chrono::steady_clock::now(), unlock(), std::this_thread::sleep_until().

#### `void updateStatsSuccess()`
- Source: `include/ingestion/adaptive_rate_limiter.h`:320
- Brief: Update statistics based on a successful response.
- Parameters: none
- Details: Update Stats Success. Implements updateStatsSuccess without additional internal calls.

#### `void updateStatsThrottle()`
- Source: `include/ingestion/adaptive_rate_limiter.h`:325
- Brief: Update statistics based on a throttled response (429).
- Parameters: none
- Details: Update Stats Throttle. Implements updateStatsThrottle without additional internal calls.

#### `~AdaptiveRateLimiter()=default`
- Source: `include/ingestion/adaptive_rate_limiter.h`:203
- Brief: n/a
- Parameters: none

### themis::ingestion::AgenticReferenceValidator

#### `AgenticReferenceValidator()`
- Source: `include/ingestion/agentic_reference_validator.h`:138
- Brief: n/a
- Parameters: none

#### `void addKnownLaw(const std::string &law_id)`
- Source: `include/ingestion/agentic_reference_validator.h`:161
- Brief: Register a known law identifier in the knowledge base.
- Parameters:
  - `law_id` (const std::string &): Identifier of the law.
- Details: Add Known Law. law_id Law identifier (e.g. "BImSchG", "StGB", "DSGVO") law_id Identifier of the law. Calls: insert().

#### `void addKnownSection(const std::string &law_id, const std::string &section)`
- Source: `include/ingestion/agentic_reference_validator.h`:169
- Brief: Register a known section within a law.
- Parameters:
  - `law_id` (const std::string &): Identifier of the law.
  - `section` (const std::string &): Input parameter.
- Details: Add Known Section. law_id Law identifier (e.g. "BImSchG") section Section/paragraph number (e.g. "4", "4a") law_id Identifier of the law. section Input parameter. Calls: insert().

#### `ReferenceValidationResult checkReference(const LegalReference &ref) const`
- Source: `include/ingestion/agentic_reference_validator.h`:195
- Brief: Check whether a reference resolves in the knowledge base.
- Parameters:
  - `ref` (const LegalReference &): n/a

#### `void clearKnowledgeBase()`
- Source: `include/ingestion/agentic_reference_validator.h`:174
- Brief: Remove all entries from the knowledge base.
- Parameters: none
- Details: Clear Knowledge Base. Calls: clear().

#### `std::vector< LegalReference > extract(const std::string &text) const`
- Source: `include/ingestion/agentic_reference_validator.h`:154
- Brief: Extract cross-references from text without validating them.
- Parameters:
  - `text` (const std::string &): Raw German legal text
- Return: Vector of extracted LegalReference objects
- Details: text Raw German legal text Vector of extracted LegalReference objects

#### `std::vector< LegalReference > extractRegex(const std::string &text) const`
- Source: `include/ingestion/agentic_reference_validator.h`:192
- Brief: Built-in regex-based reference extraction (Phase 1).
- Parameters:
  - `text` (const std::string &): n/a

#### `size_t knownLawCount() const`
- Source: `include/ingestion/agentic_reference_validator.h`:179
- Brief: Return the number of known law identifiers.
- Parameters: none

#### `void setExtractorFn(ExtractorFn fn)`
- Source: `include/ingestion/agentic_reference_validator.h`:188
- Brief: Replace the built-in regex extractor with a custom function.
- Parameters:
  - `fn` (ExtractorFn): Input parameter.
- Details: Set Extractor Fn. Pass an empty ExtractorFn{} to restore the built-in logic. fn Custom extraction function, or empty to reset fn Input parameter. Calls: std::move().

#### `ReferenceValidationReport validate(const std::string &text) const`
- Source: `include/ingestion/agentic_reference_validator.h`:146
- Brief: Extract and validate all cross-references in the given text.
- Parameters:
  - `text` (const std::string &): Raw German legal text (one provision or a full document)
- Return: Aggregated ReferenceValidationReport
- Details: text Raw German legal text (one provision or a full document) Aggregated ReferenceValidationReport

### themis::ingestion::BaseEntity

#### `bool hasEmbedding() const`
- Source: `include/ingestion/base_entity.h`:163
- Brief: Returns true when the entity carries a dense embedding.
- Parameters: none

#### `const std::string & propertyOr(const std::string &key, const std::string &default_val) const`
- Source: `include/ingestion/base_entity.h`:156
- Brief: Returns properties[key] or default_val when absent.
- Parameters:
  - `key` (const std::string &): n/a
  - `default_val` (const std::string &): n/a

### themis::ingestion::BehoerdenMapper

#### `BehoerdenMapper()`
- Source: `include/ingestion/legal_domain.h`:183
- Brief: Loads built-in mappings.
- Parameters: none

#### `void addMapping(const std::string &norm, const std::string &authority)`
- Source: `include/ingestion/legal_domain.h`:200
- Brief: Register or override a norm → authority mapping.
- Parameters:
  - `norm` (const std::string &): Input parameter.
  - `authority` (const std::string &): Input parameter.
- Details: Add Mapping. norm Input parameter. authority Input parameter. Implements addMapping without additional internal calls.

#### `std::optional< std::string > lookupAuthority(const std::string &norm_abbreviation) const`
- Source: `include/ingestion/legal_domain.h`:194
- Brief: Return the responsible authority for a norm abbreviation.
- Parameters:
  - `norm_abbreviation` (const std::string &): e.g. "BImSchG", "DSGVO", "GG"
- Return: Authority name or nullopt when unknown.
- Details: Lookup order: (1) custom mappings, (2) built-in table, (3) injected fallback function. norm_abbreviation e.g. "BImSchG", "DSGVO", "GG" Authority name or nullopt when unknown.

#### `std::size_t mappingCount() const`
- Source: `include/ingestion/legal_domain.h`:210
- Brief: Number of entries in the combined table.
- Parameters: none

#### `void setFallback(std::function< std::string(const std::string &)> fn)`
- Source: `include/ingestion/legal_domain.h`:207
- Brief: Set a fallback function called when built-in lookup fails.
- Parameters:
  - `fn` (std::function< std::string(const std::string &)>): Returns authority string or empty string on miss.
- Details: fn Returns authority string or empty string on miss.

### themis::ingestion::BescheidEntity

#### `bool empty() const`
- Source: `include/ingestion/legal_domain.h`:231
- Brief: n/a
- Parameters: none

### themis::ingestion::BescheidExtractor

#### `BescheidExtractor()=default`
- Source: `include/ingestion/legal_domain.h`:249
- Brief: n/a
- Parameters: none

#### `BescheidEntity extract(const std::string &text) const`
- Source: `include/ingestion/legal_domain.h`:258
- Brief: Extract structured fields from a Bescheid document text.
- Parameters:
  - `text` (const std::string &): Full plain text of the administrative decision.
- Return: Extracted fields; use BescheidEntity::empty() to detect documents that don't look like a Bescheid.
- Details: text Full plain text of the administrative decision. Extracted fields; use BescheidEntity::empty() to detect documents that don't look like a Bescheid.

#### `BaseEntity toEntity(const BescheidEntity &bescheid, const std::string &source_doc) const`
- Source: `include/ingestion/legal_domain.h`:266
- Brief: Convert a BescheidEntity to a BaseEntity for the graph store.
- Parameters:
  - `bescheid` (const BescheidEntity &): n/a
  - `source_doc` (const std::string &): n/a
- Details: The canonical ID is bescheid:<aktenzeichen> when aktenzeichen is non-empty, else bescheid:<hash>.

### themis::ingestion::BinaryConverter

#### `BinaryConverter()=default`
- Source: `include/ingestion/filesystem_ingester.h`:105
- Brief: n/a
- Parameters: none

### themis::ingestion::BoundedQueue

#### `BoundedQueue(const BoundedQueue &)=delete`
- Source: `include/ingestion/bounded_queue.h`:221
- Brief: n/a
- Parameters:
  - `<unnamed>` (const BoundedQueue &): n/a

#### `BoundedQueue(const QueueResourceLimitConfig &config={})`
- Source: `include/ingestion/bounded_queue.h`:215
- Brief: Construct a bounded queue with the given resource limits.
- Parameters:
  - `config` (const QueueResourceLimitConfig &): Resource limit configuration
- Details: config Resource limit configuration

#### `void clear()`
- Source: `include/ingestion/bounded_queue.h`:401
- Brief: Clear all items from the queue.
- Parameters: none

#### `std::size_t currentMemoryBytes() const`
- Source: `include/ingestion/bounded_queue.h`:393
- Brief: Get current memory usage in bytes.
- Parameters: none

#### `T dequeue()`
- Source: `include/ingestion/bounded_queue.h`:332
- Brief: Dequeue an item (blocks indefinitely until available).
- Parameters: none
- Return: Item from the front of the queue
- Details: Item from the front of the queue

#### `std::optional< T > dequeueWithTimeout(std::chrono::milliseconds timeout)`
- Source: `include/ingestion/bounded_queue.h`:313
- Brief: Dequeue an item with timeout.
- Parameters:
  - `timeout` (std::chrono::milliseconds): Maximum time to wait
- Return: std::optional containing the item if available, std::nullopt on timeout
- Details: Blocks until an item is available or the timeout expires. timeout Maximum time to wait std::optional containing the item if available, std::nullopt on timeout

#### `bool empty() const`
- Source: `include/ingestion/bounded_queue.h`:385
- Brief: Check if queue is empty.
- Parameters: none

#### `EnqueueResult enqueue(T item, bool allow_block=true)`
- Source: `include/ingestion/bounded_queue.h`:234
- Brief: Attempt to enqueue an item.
- Parameters:
  - `item` (T): Item to enqueue
  - `allow_block` (bool): If true, block until space is available (up to timeout). If false, return immediately on saturation.
- Return: EnqueueResult describing success or failure
- Details: item Item to enqueue allow_block If true, block until space is available (up to timeout). If false, return immediately on saturation. EnqueueResult describing success or failure

#### `QueueResourceLimitConfig getConfig() const`
- Source: `include/ingestion/bounded_queue.h`:414
- Brief: Get the resource limit configuration.
- Parameters: none

#### `QueueSaturationState getState() const`
- Source: `include/ingestion/bounded_queue.h`:350
- Brief: Get current saturation state.
- Parameters: none

#### `QueueResourceStats getStats() const`
- Source: `include/ingestion/bounded_queue.h`:342
- Brief: Get current queue and resource statistics.
- Parameters: none

#### `bool isSaturated() const`
- Source: `include/ingestion/bounded_queue.h`:358
- Brief: Check if the queue is saturated.
- Parameters: none

#### `bool isWarningThresholdExceeded() const`
- Source: `include/ingestion/bounded_queue.h`:367
- Brief: Check if saturation warning threshold is exceeded.
- Parameters: none

#### `BoundedQueue & operator=(const BoundedQueue &)=delete`
- Source: `include/ingestion/bounded_queue.h`:222
- Brief: n/a
- Parameters:
  - `<unnamed>` (const BoundedQueue &): n/a

#### `void setConfig(const QueueResourceLimitConfig &new_config)`
- Source: `include/ingestion/bounded_queue.h`:424
- Brief: Update the resource limit configuration.
- Parameters:
  - `new_config` (const QueueResourceLimitConfig &): n/a
- Details: Takes effect on the next enqueue operation.

#### `std::size_t size() const`
- Source: `include/ingestion/bounded_queue.h`:377
- Brief: Get current number of items in queue.
- Parameters: none

#### `std::optional< T > tryDequeue()`
- Source: `include/ingestion/bounded_queue.h`:292
- Brief: Attempt to dequeue an item (non-blocking).
- Parameters: none
- Return: std::optional containing the item if available, std::nullopt otherwise
- Details: std::optional containing the item if available, std::nullopt otherwise

#### `void updateStats(bool preserve_current_state=false)`
- Source: `include/ingestion/bounded_queue.h`:486
- Brief: Update current saturation state based on queue occupancy.
- Parameters:
  - `preserve_current_state` (bool): n/a
- Details: Called after enqueue or dequeue to recalculate the saturation state. Must be called while holding the lock.

#### `EnqueueResult waitForSpace(std::unique_lock< std::mutex > &lock, T item, std::size_t item_size)`
- Source: `include/ingestion/bounded_queue.h`:444
- Brief: Wait for space to become available in the queue.
- Parameters:
  - `lock` (std::unique_lock< std::mutex > &): n/a
  - `item` (T): n/a
  - `item_size` (std::size_t): n/a
- Return: EnqueueResult with success=true if space became available, or success=false with is_timeout=true if timeout expired
- Details: Blocks until either the queue has space or the timeout expires. EnqueueResult with success=true if space became available, or success=false with is_timeout=true if timeout expired

#### `~BoundedQueue()=default`
- Source: `include/ingestion/bounded_queue.h`:218
- Brief: n/a
- Parameters: none

### themis::ingestion::CanaryDeploymentManager

#### `bool CanProgressToNextPhase() const`
- Source: `include/ingestion/canary_deployment_manager.h`:141
- Brief: Check if ready to progress to next phase.
- Parameters: none
- Return: true if all progression criteria met
- Details: Returns true if: Quality gate passed (metrics within tolerance) Minimum query count collected (e.g., 1000 queries) Phase duration completed (e.g., 1 hour per phase) true if all progression criteria met

#### `CanaryDeploymentManager(const CanaryDeploymentManager &)=delete`
- Source: `include/ingestion/canary_deployment_manager.h`:99
- Brief: n/a
- Parameters:
  - `<unnamed>` (const CanaryDeploymentManager &): n/a

#### `CanaryDeploymentManager(uint32_t reindex_version, const std::string &index_path)`
- Source: `include/ingestion/canary_deployment_manager.h`:94
- Brief: Create a canary deployment manager.
- Parameters:
  - `reindex_version` (uint32_t): Version number being deployed (for tracking)
  - `index_path` (const std::string &): Path to index being upgraded
- Details: reindex_version Version number being deployed (for tracking) index_path Path to index being upgraded

#### `bool CheckQualityGate()`
- Source: `include/ingestion/canary_deployment_manager.h`:129
- Brief: Check if phase metrics meet quality gates.
- Parameters: none
- Return: true if all metrics pass, false if regression detected
- Details: true if all metrics pass, false if regression detected

#### `CanaryMetrics ComputePhaseMetrics(const std::vector< QueryRecord > &records) const`
- Source: `include/ingestion/canary_deployment_manager.h`:232
- Brief: Compute aggregated metrics from query records.
- Parameters:
  - `records` (const std::vector< QueryRecord > &): Queries recorded for this phase
- Return: Aggregated CanaryMetrics
- Details: records Queries recorded for this phase Aggregated CanaryMetrics

#### `void EmitOTLPEvent(const std::string &event_type, const std::string &details)`
- Source: `include/ingestion/canary_deployment_manager.h`:207
- Brief: Emit OTLP event for phase progression or rollback.
- Parameters:
  - `event_type` (const std::string &): Type of event (e.g., "canary_progress", "canary_rollback")
  - `details` (const std::string &): Event details (JSON string)
- Details: event_type Type of event (e.g., "canary_progress", "canary_rollback") details Event details (JSON string)

#### `CanaryPhase GetCurrentPhase() const`
- Source: `include/ingestion/canary_deployment_manager.h`:180
- Brief: Get current phase.
- Parameters: none
- Return: Active canary phase
- Details: Active canary phase

#### `std::chrono::seconds GetMinPhaseDuration(CanaryPhase phase)`
- Source: `include/ingestion/canary_deployment_manager.h`:174
- Brief: Get the minimum required duration for a phase.
- Parameters:
  - `phase` (CanaryPhase): Target phase
- Return: Minimum duration for the phase
- Details: phase Target phase Minimum duration for the phase

#### `size_t GetMinQueryCountForPhase(CanaryPhase phase)`
- Source: `include/ingestion/canary_deployment_manager.h`:167
- Brief: Get the minimum query count needed for a phase.
- Parameters:
  - `phase` (CanaryPhase): Target phase
- Return: Required query volume for progression
- Details: phase Target phase Required query volume for progression

#### `std::vector< CanaryMetrics > GetPhaseHistory() const`
- Source: `include/ingestion/canary_deployment_manager.h`:200
- Brief: Get all phase metrics history.
- Parameters: none
- Return: Vector of CanaryMetrics for all completed phases
- Details: Vector of CanaryMetrics for all completed phases

#### `CanaryMetrics GetPhaseMetrics() const`
- Source: `include/ingestion/canary_deployment_manager.h`:123
- Brief: Get current phase metrics.
- Parameters: none
- Return: Aggregated metrics for current phase
- Details: Aggregated metrics for current phase

#### `std::chrono::system_clock::time_point GetPhaseStartTime() const`
- Source: `include/ingestion/canary_deployment_manager.h`:186
- Brief: Get phase start time.
- Parameters: none
- Return: Timestamp when current phase started
- Details: Timestamp when current phase started

#### `int GetTrafficPercentage() const`
- Source: `include/ingestion/canary_deployment_manager.h`:194
- Brief: Get traffic percentage for current phase.
- Parameters: none
- Return: Traffic allocation (5, 10, 25, 50, or 100)
- Details: Traffic allocation (5, 10, 25, 50, or 100)

#### `void ProgressToNextPhase()`
- Source: `include/ingestion/canary_deployment_manager.h`:151
- Brief: Progress to next phase.
- Parameters: none
- Throws:
  - std::logic_error: if already at production phase or progression not ready
- Details: Transitions from current phase to next (e.g., 5% → 10%). Updates traffic allocation and resets phase metrics. std::logic_error if already at production phase or progression not ready

#### `void RecordQuery(const std::string &query_id, double latency_ms, bool success, double recall_at_10=0.0)`
- Source: `include/ingestion/canary_deployment_manager.h`:116
- Brief: Record a query execution result.
- Parameters:
  - `query_id` (const std::string &): Unique query identifier
  - `latency_ms` (double): Query execution time in milliseconds
  - `success` (bool): True if query succeeded, false if failed
  - `recall_at_10` (double): Retrieved recall@10 for this query (if known)
- Details: query_id Unique query identifier latency_ms Query execution time in milliseconds success True if query succeeded, false if failed recall_at_10 Retrieved recall@10 for this query (if known)

#### `bool RollbackToPreviousVersion()`
- Source: `include/ingestion/canary_deployment_manager.h`:160
- Brief: Rollback to previous version.
- Parameters: none
- Return: true if rollback succeeded, false otherwise
- Details: Restores previous index version and emits OTLP event. true if rollback succeeded, false otherwise

#### `void StartPhase(CanaryPhase phase, const CanaryMetrics &baseline_metrics)`
- Source: `include/ingestion/canary_deployment_manager.h`:107
- Brief: Start a canary deployment phase.
- Parameters:
  - `phase` (CanaryPhase): Target phase (5%, 10%, 25%, 50%, or 100%)
  - `baseline_metrics` (const CanaryMetrics &): Baseline metrics from previous phase (for comparison)
- Details: phase Target phase (5%, 10%, 25%, 50%, or 100%) baseline_metrics Baseline metrics from previous phase (for comparison)

#### `CanaryDeploymentManager & operator=(const CanaryDeploymentManager &)=delete`
- Source: `include/ingestion/canary_deployment_manager.h`:100
- Brief: n/a
- Parameters:
  - `<unnamed>` (const CanaryDeploymentManager &): n/a

#### `~CanaryDeploymentManager()`
- Source: `include/ingestion/canary_deployment_manager.h`:96
- Brief: n/a
- Parameters: none

### themis::ingestion::CanaryMetrics

#### `bool PassesQualityGate(const CanaryMetrics &baseline, double metric_tolerance_pp=2.0, double latency_tolerance_ms=100.0) const`
- Source: `include/ingestion/canary_deployment_manager.h`:63
- Brief: Check if metrics are within acceptable range.
- Parameters:
  - `baseline` (const CanaryMetrics &): Previous phase metrics
  - `metric_tolerance_pp` (double): Tolerance in percentage points (default 2pp)
  - `latency_tolerance_ms` (double): Tolerance for latency in ms (default 100ms)
- Return: true if all metrics pass, false if regression detected
- Details: baseline Previous phase metrics metric_tolerance_pp Tolerance in percentage points (default 2pp) latency_tolerance_ms Tolerance for latency in ms (default 100ms) true if all metrics pass, false if regression detected

### themis::ingestion::CdcConnector

#### `CdcConnector()`
- Source: `include/ingestion/cdc_connector.h`:106
- Brief: n/a
- Parameters: none

#### `CdcConnector(const CdcConnector &)=delete`
- Source: `include/ingestion/cdc_connector.h`:110
- Brief: n/a
- Parameters:
  - `<unnamed>` (const CdcConnector &): n/a

#### `size_t getDocumentCount() const override`
- Source: `include/ingestion/cdc_connector.h`:135
- Brief: Estimate available event count.
- Parameters: none
- Details: Returns 0 when the total is not known in advance (streaming sources typically do not expose a count up front).

#### `IngestionStats ingest(const std::string &target_collection, ProgressCallback progress_callback) override`
- Source: `include/ingestion/cdc_connector.h`:148
- Brief: Consume CDC events from the stream and ingest each as a document.
- Parameters:
  - `target_collection` (const std::string &): Input parameter.
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: Ingest. Events are fetched in batches of batch_size. Progress callbacks are invoked after each batch. Consumption stops when max_events is reached, the stream is drained, or the poll timeout expires with no new events. When THEMIS_ENABLE_CDC_STREAM is not defined and no test mock is present, returns immediately with a CONNECTOR_NOT_SUPPORTED error. target_collection Input parameter. progress_callback Input parameter. Return value. Calls: std::move().

#### `bool initialize(const SourceConfig &config) override`
- Source: `include/ingestion/cdc_connector.h`:119
- Brief: Initialize the connector from a source configuration.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: true on success
- Details: Initialize. config Must have type == SourceType::CDC; location is the database connection URL. true on success config Input parameter. True when the operation succeeds. Implements initialize without additional internal calls.

#### `bool isAvailable() const override`
- Source: `include/ingestion/cdc_connector.h`:127
- Brief: Check whether the CDC stream source is reachable.
- Parameters: none
- Details: Attempts to open and immediately close a connection to the database. Returns true when a test mock is injected.

#### `CdcConnector & operator=(const CdcConnector &)=delete`
- Source: `include/ingestion/cdc_connector.h`:111
- Brief: n/a
- Parameters:
  - `<unnamed>` (const CdcConnector &): n/a

#### `void setCdcEventFetchForTesting(CdcEventFetchFn fn)`
- Source: `include/ingestion/cdc_connector.h`:194
- Brief: Set Cdc Event Fetch For Testing.
- Parameters:
  - `fn` (CdcEventFetchFn): Input parameter.
- Details: fn Input parameter. Calls: setEventBatchProvider(), std::move().

#### `void setEventBatchProvider(CdcEventFetchFn fn)`
- Source: `include/ingestion/cdc_connector.h`:193
- Brief: Inject a CDC event-batch provider.
- Parameters:
  - `fn` (CdcEventFetchFn): Input parameter.
- Details: Set Event Batch Provider. When set, every replication-stream poll that would normally be executed against a live database is replaced by calls to fn. Pass an empty CdcEventFetchFn{} to restore the real stream path. fn Input parameter. Calls: setCdcEventFetchForTesting(), std::move().

#### `void setRetryConfig(const RetryConfig &config)`
- Source: `include/ingestion/cdc_connector.h`:154
- Brief: Configure retry behaviour for this connector.
- Parameters:
  - `config` (const RetryConfig &): Input parameter.
- Details: Set Retry Config. config Input parameter. Implements setRetryConfig without additional internal calls.

#### `~CdcConnector() override`
- Source: `include/ingestion/cdc_connector.h`:107
- Brief: n/a
- Parameters: none

### themis::ingestion::CdcConnector::Impl

#### `Impl()=default`
- Source: `src/ingestion/cdc_connector.cpp`:475
- Brief: n/a
- Parameters: none

#### `void finaliseStats(IngestionStats &stats, const std::chrono::steady_clock::time_point &start)`
- Source: `src/ingestion/cdc_connector.cpp`:953
- Brief: Finalise Stats.
- Parameters:
  - `stats` (IngestionStats &): Input/output parameter.
  - `start` (const std::chrono::steady_clock::time_point &): Input parameter.
- Details: stats Input/output parameter. start Input parameter. Calls: std::chrono::steady_clock::now(), count().

#### `size_t getDocumentCount() const`
- Source: `src/ingestion/cdc_connector.cpp`:564
- Brief: n/a
- Parameters: none

#### `IngestionStats ingest(const std::string &, ProgressCallback progress_callback)`
- Source: `src/ingestion/cdc_connector.cpp`:576
- Brief: Ingest.
- Parameters:
  - `<unnamed>` (const std::string &): n/a
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: param Input parameter. progress_callback Input parameter. Return value. Calls: std::chrono::steady_clock::now(), empty(), addError(), finaliseStats(), ingestFromMock(), ingestFromStream().

#### `void ingestFromMock(IngestionStats &stats, ProgressCallback &progress_callback)`
- Source: `src/ingestion/cdc_connector.cpp`:706
- Brief: Ingest From Mock.
- Parameters:
  - `stats` (IngestionStats &): Input/output parameter.
  - `progress_callback` (ProgressCallback &): Input/output parameter.
- Details: stats Input/output parameter. progress_callback Input/output parameter. Calls: event_fetch_fn_(), empty(), processEvent(), progress_callback(), std::to_string(), addError(), std::string(), what().

#### `bool initialize(const SourceConfig &config)`
- Source: `src/ingestion/cdc_connector.cpp`:484
- Brief: Initialize.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: True when the operation succeeds.
- Details: config Input parameter. True when the operation succeeds. Calls: find(), end(), opt(), empty(), splitCommaCdc(), std::transform(), begin(), std::toupper().

#### `bool isAvailable() const`
- Source: `src/ingestion/cdc_connector.cpp`:541
- Brief: n/a
- Parameters: none

#### `bool isOperationAllowed(CdcEvent::Operation op) const`
- Source: `src/ingestion/cdc_connector.cpp`:631
- Brief: n/a
- Parameters:
  - `op` (CdcEvent::Operation): n/a

#### `bool isTableAllowed(const std::string &table) const`
- Source: `src/ingestion/cdc_connector.cpp`:645
- Brief: n/a
- Parameters:
  - `table` (const std::string &): n/a

#### `void processEvent(const CdcEvent &ev, IngestionStats &stats)`
- Source: `src/ingestion/cdc_connector.cpp`:663
- Brief: -------------------------------------------------------------------- Process a single event into stats --------------------------------------------------------------------
- Parameters:
  - `ev` (const CdcEvent &): Input parameter.
  - `stats` (IngestionStats &): Input/output parameter.
- Details: ev Input parameter. stats Input/output parameter. Calls: isOperationAllowed(), isTableAllowed(), cdcEventToJson(), cdcEventToText(), size(), empty(), addError().

#### `void setCdcEventFetchForTesting(CdcEventFetchFn fn)`
- Source: `src/ingestion/cdc_connector.cpp`:625
- Brief: Set Cdc Event Fetch For Testing.
- Parameters:
  - `fn` (CdcEventFetchFn): Input parameter.
- Details: fn Input parameter. Calls: std::move().

#### `void setRetryConfig(const RetryConfig &c)`
- Source: `src/ingestion/cdc_connector.cpp`:619
- Brief: Set Retry Config.
- Parameters:
  - `c` (const RetryConfig &): Input parameter.
- Details: c Input parameter. Implements setRetryConfig without additional internal calls.

#### `~Impl()=default`
- Source: `src/ingestion/cdc_connector.cpp`:476
- Brief: n/a
- Parameters: none

### themis::ingestion::CheckpointStore

#### `CheckpointStore(const std::string &checkpoint_dir)`
- Source: `include/ingestion/ingestion_manager.h`:701
- Brief: Construct a store rooted at the given directory.
- Parameters:
  - `checkpoint_dir` (const std::string &): Directory where checkpoint files are persisted. The directory must already exist (this class does not create it).
- Details: checkpoint_dir Directory where checkpoint files are persisted. The directory must already exist (this class does not create it).

#### `std::string checkpointPath(const std::string &source_id) const`
- Source: `include/ingestion/ingestion_manager.h`:729
- Brief: n/a
- Parameters:
  - `source_id` (const std::string &): n/a

#### `bool clear(const std::string &source_id)`
- Source: `include/ingestion/ingestion_manager.h`:721
- Brief: Delete the checkpoint file for a source.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
- Return: true if the file existed and was removed
- Details: Clear. true if the file existed and was removed source_id Identifier of the source. True when the operation succeeds. Calls: lock(), std::filesystem::remove(), checkpointPath().

#### `bool exists(const std::string &source_id) const`
- Source: `include/ingestion/ingestion_manager.h`:726
- Brief: Check whether a checkpoint exists for a source.
- Parameters:
  - `source_id` (const std::string &): n/a

#### `bool read(const std::string &source_id, IngestionCheckpoint &out) const`
- Source: `include/ingestion/ingestion_manager.h`:715
- Brief: Read the checkpoint for a source.
- Parameters:
  - `source_id` (const std::string &): Source whose checkpoint to read
  - `out` (IngestionCheckpoint &): Populated on success
- Return: true if a checkpoint exists and was read successfully
- Details: source_id Source whose checkpoint to read out Populated on success true if a checkpoint exists and was read successfully

#### `bool write(const IngestionCheckpoint &cp)`
- Source: `include/ingestion/ingestion_manager.h`:707
- Brief: Write (or overwrite) a checkpoint to disk.
- Parameters:
  - `cp` (const IngestionCheckpoint &): Input parameter.
- Return: true on success
- Details: Write. true on success cp Input parameter. True when the operation succeeds. Calls: lock(), f(), checkpointPath(), good().

### themis::ingestion::ChunkingMetadata

#### `ChunkingMetadata from_json(const nlohmann::json &j)`
- Source: `include/ingestion/reindex_decision_engine.h`:78
- Brief: Load from JSON.
- Parameters:
  - `j` (const nlohmann::json &): JSON object to parse.
- Return: Deserialized ChunkingMetadata.
- Details: j JSON object to parse. Deserialized ChunkingMetadata.

#### `nlohmann::json to_json() const`
- Source: `include/ingestion/reindex_decision_engine.h`:71
- Brief: Convert to JSON.
- Parameters: none
- Return: JSON object with all ChunkingMetadata fields.
- Details: JSON object with all ChunkingMetadata fields.

### themis::ingestion::ConnectorPluginRegistry

#### `ConnectorPluginRegistry()=default`
- Source: `include/ingestion/ingestion_manager.h`:1466
- Brief: n/a
- Parameters: none

#### `std::unique_ptr< ISourceConnector > create(const std::string &plugin_name) const`
- Source: `include/ingestion/ingestion_manager.h`:1496
- Brief: Invoke the factory for plugin_name and return a new connector.
- Parameters:
  - `plugin_name` (const std::string &): n/a
- Return: New connector instance, or nullptr if the name is not registered or the factory returns nullptr.
- Details: New connector instance, or nullptr if the name is not registered or the factory returns nullptr.

#### `bool isRegistered(const std::string &plugin_name) const`
- Source: `include/ingestion/ingestion_manager.h`:1488
- Brief: Check whether a factory is registered for plugin_name.
- Parameters:
  - `plugin_name` (const std::string &): n/a

#### `std::vector< std::string > listPlugins() const`
- Source: `include/ingestion/ingestion_manager.h`:1501
- Brief: Return a sorted list of all registered plugin names.
- Parameters: none

#### `void registerFactory(const std::string &plugin_name, ConnectorFactory factory)`
- Source: `include/ingestion/ingestion_manager.h`:1476
- Brief: Register a factory under the given plugin name.
- Parameters:
  - `plugin_name` (const std::string &): Name of the plugin.
  - `factory` (ConnectorFactory): Input parameter.
- Details: Register Factory. Re-registering an existing name silently replaces the previous factory. plugin_name Non-empty identifier for the plugin factory Zero-argument callable returning a new connector plugin_name Name of the plugin. factory Input parameter. Calls: lock(), std::move().

#### `bool unregisterFactory(const std::string &plugin_name)`
- Source: `include/ingestion/ingestion_manager.h`:1483
- Brief: Remove the factory registered under plugin_name.
- Parameters:
  - `plugin_name` (const std::string &): Name of the plugin.
- Return: true if the name was registered and has been removed
- Details: Unregister Factory. true if the name was registered and has been removed plugin_name Name of the plugin. True when the operation succeeds. Calls: lock(), erase().

### themis::ingestion::ConsistentHashRing

#### `ConsistentHashRing(size_t virtual_nodes_per_node=kDefaultVirtualNodes)`
- Source: `include/ingestion/ingestion_coordinator.h`:287
- Brief: n/a
- Parameters:
  - `virtual_nodes_per_node` (size_t): n/a

#### `void addNode(const std::string &node_id)`
- Source: `include/ingestion/ingestion_coordinator.h`:290
- Brief: Add a node to the ring.
- Parameters:
  - `node_id` (const std::string &): Identifier of the node.
- Details: Add Node. node_id Identifier of the node. Calls: std::find(), begin(), end(), push_back(), hashKey(), vnodeKey().

#### `bool empty() const`
- Source: `include/ingestion/ingestion_coordinator.h`:302
- Brief: n/a
- Parameters: none
- Return: true when no nodes are registered.
- Details: true when no nodes are registered.

#### `std::string getNode(const std::string &key) const`
- Source: `include/ingestion/ingestion_coordinator.h`:299
- Brief: Look up the node responsible for key.
- Parameters:
  - `key` (const std::string &): n/a
- Return: Node ID, or empty string when the ring is empty.
- Details: Node ID, or empty string when the ring is empty.

#### `uint64_t hashKey(const std::string &key) const`
- Source: `include/ingestion/ingestion_coordinator.h`:312
- Brief: n/a
- Parameters:
  - `key` (const std::string &): n/a

#### `size_t nodeCount() const`
- Source: `include/ingestion/ingestion_coordinator.h`:305
- Brief: n/a
- Parameters: none
- Return: Number of distinct physical nodes registered.
- Details: Number of distinct physical nodes registered.

#### `void removeNode(const std::string &node_id)`
- Source: `include/ingestion/ingestion_coordinator.h`:293
- Brief: Remove a node from the ring (no-op if node is not present).
- Parameters:
  - `node_id` (const std::string &): Identifier of the node.
- Details: Remove Node. node_id Identifier of the node. Calls: std::find(), begin(), end(), erase(), hashKey(), vnodeKey().

### themis::ingestion::CrossDocumentLinker

#### `CrossDocumentLinker()=default`
- Source: `include/ingestion/legal_domain.h`:288
- Brief: n/a
- Parameters: none

#### `std::vector< EntityRelation > linkDocumentBatch(const ExtractionContext &source, const std::vector< ExtractionContext > &targets) const`
- Source: `include/ingestion/legal_domain.h`:307
- Brief: Batch overload: link one source context against many targets.
- Parameters:
  - `source` (const ExtractionContext &): Context that references others.
  - `targets` (const std::vector< ExtractionContext > &): Contexts to search for matching entity IDs.
- Return: All cross-document edges found.
- Details: source Context that references others. targets Contexts to search for matching entity IDs. All cross-document edges found.

#### `std::vector< EntityRelation > linkDocuments(const ExtractionContext &ctx1, const ExtractionContext &ctx2) const`
- Source: `include/ingestion/legal_domain.h`:297
- Brief: Generate cross-document relation edges.
- Parameters:
  - `ctx1` (const ExtractionContext &): Source context (contains referencing entities).
  - `ctx2` (const ExtractionContext &): Target context (contains referenced entities).
- Return: Vector of CITES / AMENDS edges.
- Details: ctx1 Source context (contains referencing entities). ctx2 Target context (contains referenced entities). Vector of CITES / AMENDS edges.

### themis::ingestion::DatabaseConnector

#### `DatabaseConnector()`
- Source: `include/ingestion/database_connector.h`:97
- Brief: n/a
- Parameters: none

#### `DatabaseConnector(const DatabaseConnector &)=delete`
- Source: `include/ingestion/database_connector.h`:101
- Brief: n/a
- Parameters:
  - `<unnamed>` (const DatabaseConnector &): n/a

#### `size_t getDocumentCount() const override`
- Source: `include/ingestion/database_connector.h`:126
- Brief: Estimate the total row count.
- Parameters: none
- Details: Executes SELECT COUNT(*) FROM (<query>) AS __count when the ODBC driver supports it, or returns 0 when unavailable.

#### `IngestionStats ingest(const std::string &target_collection, ProgressCallback progress_callback) override`
- Source: `include/ingestion/database_connector.h`:138
- Brief: Execute the configured query and ingest each row as a document.
- Parameters:
  - `target_collection` (const std::string &): Input parameter.
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: Ingest. Rows are fetched in batches of batch_size and converted to document text. Progress callbacks are invoked after each batch. Pagination stops when max_rows is reached or the result set is exhausted. When THEMIS_ENABLE_ODBC is not defined and no test mock is present, returns immediately with a CONNECTOR_NOT_SUPPORTED error. target_collection Input parameter. progress_callback Input parameter. Return value. Calls: std::move().

#### `bool initialize(const SourceConfig &config) override`
- Source: `include/ingestion/database_connector.h`:110
- Brief: Initialize the connector from a source configuration.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: true on success
- Details: Initialize. config Must have type == SourceType::DATABASE; location is the JDBC connection URL. true on success config Input parameter. True when the operation succeeds. Implements initialize without additional internal calls.

#### `bool isAvailable() const override`
- Source: `include/ingestion/database_connector.h`:118
- Brief: Check whether the database is reachable.
- Parameters: none
- Details: Attempts to open and immediately close an ODBC connection. Returns true when a test mock is injected.

#### `DatabaseConnector & operator=(const DatabaseConnector &)=delete`
- Source: `include/ingestion/database_connector.h`:102
- Brief: n/a
- Parameters:
  - `<unnamed>` (const DatabaseConnector &): n/a

#### `void setRetryConfig(const RetryConfig &config)`
- Source: `include/ingestion/database_connector.h`:144
- Brief: Configure retry behaviour for this connector.
- Parameters:
  - `config` (const RetryConfig &): Input parameter.
- Details: Set Retry Config. config Input parameter. Implements setRetryConfig without additional internal calls.

#### `void setRowBatchProvider(RowFetchFn fn)`
- Source: `include/ingestion/database_connector.h`:166
- Brief: Inject a database row-batch provider.
- Parameters:
  - `fn` (RowFetchFn): Input parameter.
- Details: Set Row Batch Provider. When set, every database query that would normally be executed via ODBC is replaced by calls to fn. Pass an empty RowFetchFn{} to restore the real ODBC path. fn Input parameter. Calls: setRowFetchForTesting(), std::move().

#### `void setRowFetchForTesting(RowFetchFn fn)`
- Source: `include/ingestion/database_connector.h`:167
- Brief: Set Row Fetch For Testing.
- Parameters:
  - `fn` (RowFetchFn): Input parameter.
- Details: fn Input parameter. Calls: setRowBatchProvider(), std::move().

#### `~DatabaseConnector() override`
- Source: `include/ingestion/database_connector.h`:98
- Brief: n/a
- Parameters: none

### themis::ingestion::DatabaseConnector::Impl

#### `Impl()=default`
- Source: `src/ingestion/database_connector.cpp`:319
- Brief: n/a
- Parameters: none

#### `void finaliseStats(IngestionStats &stats, const std::chrono::steady_clock::time_point &start)`
- Source: `src/ingestion/database_connector.cpp`:800
- Brief: Finalise Stats.
- Parameters:
  - `stats` (IngestionStats &): Input/output parameter.
  - `start` (const std::chrono::steady_clock::time_point &): Input parameter.
- Details: stats Input/output parameter. start Input parameter. Calls: std::chrono::steady_clock::now(), count().

#### `size_t getDocumentCount() const`
- Source: `src/ingestion/database_connector.cpp`:418
- Brief: n/a
- Parameters: none

#### `IngestionStats ingest(const std::string &, ProgressCallback progress_callback)`
- Source: `src/ingestion/database_connector.cpp`:468
- Brief: Ingest.
- Parameters:
  - `<unnamed>` (const std::string &): n/a
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: param Input parameter. progress_callback Input parameter. Return value. Calls: std::chrono::steady_clock::now(), empty(), addError(), finaliseStats(), ingestFromMock(), ingestFromOdbc().

#### `void ingestFromMock(IngestionStats &stats, ProgressCallback &progress_callback)`
- Source: `src/ingestion/database_connector.cpp`:538
- Brief: Ingest From Mock.
- Parameters:
  - `stats` (IngestionStats &): Input/output parameter.
  - `progress_callback` (ProgressCallback &): Input/output parameter.
- Details: stats Input/output parameter. progress_callback Input/output parameter. Calls: row_fetch_fn_(), empty(), rowToText(), rowToJson(), size(), addError(), progress_callback(), std::to_string().

#### `bool initialize(const SourceConfig &config)`
- Source: `src/ingestion/database_connector.cpp`:328
- Brief: Initialize.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: True when the operation succeeds.
- Details: config Input parameter. True when the operation succeeds. Calls: find(), end(), parseJdbcUrl(), opt(), empty(), splitComma(), std::stoull(), std::stoi().

#### `bool isAvailable() const`
- Source: `src/ingestion/database_connector.cpp`:377
- Brief: n/a
- Parameters: none

#### `void setRetryConfig(const RetryConfig &c)`
- Source: `src/ingestion/database_connector.cpp`:511
- Brief: Set Retry Config.
- Parameters:
  - `c` (const RetryConfig &): Input parameter.
- Details: c Input parameter. Implements setRetryConfig without additional internal calls.

#### `void setRowFetchForTesting(RowFetchFn fn)`
- Source: `src/ingestion/database_connector.cpp`:517
- Brief: Set Row Fetch For Testing.
- Parameters:
  - `fn` (RowFetchFn): Input parameter.
- Details: fn Input parameter. Calls: std::move().

#### `~Impl()=default`
- Source: `src/ingestion/database_connector.cpp`:320
- Brief: n/a
- Parameters: none

### themis::ingestion::DeonticExtraction

#### `DeonticExtraction()`
- Source: `include/ingestion/deontic_extractor.h`:159
- Brief: n/a
- Parameters: none

#### `bool hasCategory() const`
- Source: `include/ingestion/deontic_extractor.h`:162
- Brief: Returns true when at least one deontic category was identified.
- Parameters: none

#### `DeonticCategory primaryCategory() const`
- Source: `include/ingestion/deontic_extractor.h`:165
- Brief: Returns the primary (first) deontic category, or UNKNOWN.
- Parameters: none

### themis::ingestion::DeonticExtractor

#### `DeonticExtractor()`
- Source: `include/ingestion/deontic_extractor.h`:197
- Brief: n/a
- Parameters: none

#### `DeonticExtraction extract(const std::string &text) const`
- Source: `include/ingestion/deontic_extractor.h`:210
- Brief: Extract deontic information from a single text fragment.
- Parameters:
  - `text` (const std::string &): Raw German legal text (single provision or sentence)
- Return: Populated DeonticExtraction struct
- Details: Runs the configured extractor (regex by default) against the supplied text and returns a fully populated DeonticExtraction. Patterns are applied in priority order: PROHIBITION before PERMISSION, to avoid false-positive permission matches on "darf nicht" phrases. text Raw German legal text (single provision or sentence) Populated DeonticExtraction struct

#### `std::vector< ExtractedEntity > extractEntities(const std::string &text) const`
- Source: `include/ingestion/deontic_extractor.h`:218
- Brief: Extract entities (law_reference, person_role, etc.) from text.
- Parameters:
  - `text` (const std::string &): Raw German legal text
- Return: Vector of recognized entities
- Details: text Raw German legal text Vector of recognized entities

#### `std::vector< ExtractedEntity > extractEntitiesRegex(const std::string &text) const`
- Source: `include/ingestion/deontic_extractor.h`:247
- Brief: Extract entities using compiled regex patterns.
- Parameters:
  - `text` (const std::string &): n/a

#### `DeonticExtraction extractRegex(const std::string &text) const`
- Source: `include/ingestion/deontic_extractor.h`:244
- Brief: Built-in regex-based extraction (Phase 1).
- Parameters:
  - `text` (const std::string &): n/a

#### `double getConfidenceThreshold() const`
- Source: `include/ingestion/deontic_extractor.h`:231
- Brief: Return the current confidence threshold.
- Parameters: none

#### `void setConfidenceThreshold(double threshold)`
- Source: `include/ingestion/deontic_extractor.h`:228
- Brief: Set the minimum confidence threshold for reported categories.
- Parameters:
  - `threshold` (double): Input parameter.
- Details: Set Confidence Threshold. Matches with confidence below this value are added to warnings rather than deontic_categories. threshold Value in [0, 1], default 0.75 threshold Input parameter. Implements setConfidenceThreshold without additional internal calls.

#### `void setExtractorFn(ExtractorFn fn)`
- Source: `include/ingestion/deontic_extractor.h`:240
- Brief: Replace the default regex extractor with a custom function.
- Parameters:
  - `fn` (ExtractorFn): Input parameter.
- Details: Set Extractor Fn. Pass an empty ExtractorFn{} to restore the built-in regex logic. fn Custom extraction function, or empty to reset fn Input parameter. Calls: std::move().

### themis::ingestion::DeonticObligation

#### `DeonticObligation()`
- Source: `include/ingestion/deontic_extractor.h`:134
- Brief: n/a
- Parameters: none

#### `DeonticObligation(std::string actor_, std::string action_, std::string cond, double conf=1.0)`
- Source: `include/ingestion/deontic_extractor.h`:135
- Brief: n/a
- Parameters:
  - `actor_` (std::string): n/a
  - `action_` (std::string): n/a
  - `cond` (std::string): n/a
  - `conf` (double): n/a

### themis::ingestion::DiagnosticEmitter

#### `DiagnosticEmitter()=default`
- Source: `include/ingestion/ingestion_diagnostic_emitter.h`:170
- Brief: Construct a diagnostic emitter.
- Parameters: none

#### `DiagnosticEmitter(const DiagnosticEmitter &)=delete`
- Source: `include/ingestion/ingestion_diagnostic_emitter.h`:175
- Brief: n/a
- Parameters:
  - `<unnamed>` (const DiagnosticEmitter &): n/a

#### `DiagnosticSeverity calculateSeverity(IncidentCategory category)`
- Source: `include/ingestion/ingestion_diagnostic_emitter.h`:380
- Brief: Calculate severity level for an incident category.
- Parameters:
  - `category` (IncidentCategory): n/a

#### `IncidentCategory categorizeError(IngestionErrorCode code)`
- Source: `include/ingestion/ingestion_diagnostic_emitter.h`:335
- Brief: Categorize an error code into an incident category.
- Parameters:
  - `code` (IngestionErrorCode): n/a

#### `void clearListeners()`
- Source: `include/ingestion/ingestion_diagnostic_emitter.h`:209
- Brief: Clear all registered listeners.
- Parameters: none

#### `void emit(DiagnosticIncident incident)`
- Source: `include/ingestion/ingestion_diagnostic_emitter.h`:232
- Brief: Emit a diagnostic incident.
- Parameters:
  - `incident` (DiagnosticIncident): Diagnostic incident to emit
- Details: Invokes all registered listeners with the incident details. Thread-safe; can be called from multiple threads. incident Diagnostic incident to emit

#### `std::string emitFromError(const ErrorContext &error_context)`
- Source: `include/ingestion/ingestion_diagnostic_emitter.h`:268
- Brief: Emit an incident based on an error context.
- Parameters:
  - `error_context` (const ErrorContext &): Error context to convert
- Return: Generated incident ID
- Details: Converts an ErrorContext into a DiagnosticIncident and emits it. error_context Error context to convert Generated incident ID

#### `std::string generateIncidentId()`
- Source: `include/ingestion/ingestion_diagnostic_emitter.h`:327
- Brief: Generate a unique incident identifier.
- Parameters: none

#### `std::size_t getIncidentCount(IncidentCategory category) const`
- Source: `include/ingestion/ingestion_diagnostic_emitter.h`:291
- Brief: Get statistics for incidents in a category.
- Parameters:
  - `category` (IncidentCategory): Incident category
- Return: Number of incidents in this category since emitter creation
- Details: category Incident category Number of incidents in this category since emitter creation

#### `std::size_t getListenerCount() const`
- Source: `include/ingestion/ingestion_diagnostic_emitter.h`:217
- Brief: Get the number of registered listeners.
- Parameters: none

#### `std::string getRemediationHint(IncidentCategory category)`
- Source: `include/ingestion/ingestion_diagnostic_emitter.h`:403
- Brief: Get remediation hint for an incident category.
- Parameters:
  - `category` (IncidentCategory): n/a

#### `std::string getRunbookLink(IncidentCategory category)`
- Source: `include/ingestion/ingestion_diagnostic_emitter.h`:437
- Brief: Get runbook link for an incident category.
- Parameters:
  - `category` (IncidentCategory): n/a

#### `std::size_t getTotalIncidentCount() const`
- Source: `include/ingestion/ingestion_diagnostic_emitter.h`:301
- Brief: Get total incident count across all categories.
- Parameters: none

#### `DiagnosticEmitter & operator=(const DiagnosticEmitter &)=delete`
- Source: `include/ingestion/ingestion_diagnostic_emitter.h`:176
- Brief: n/a
- Parameters:
  - `<unnamed>` (const DiagnosticEmitter &): n/a

#### `int registerListener(DiagnosticListener listener)`
- Source: `include/ingestion/ingestion_diagnostic_emitter.h`:189
- Brief: Register a listener for all incident notifications.
- Parameters:
  - `listener` (DiagnosticListener): Callback function to invoke on incidents
- Return: Listener ID (can be used to unregister)
- Details: Multiple listeners can be registered and will all be invoked when an incident is emitted. listener Callback function to invoke on incidents Listener ID (can be used to unregister)

#### `void resetCounters()`
- Source: `include/ingestion/ingestion_diagnostic_emitter.h`:313
- Brief: Reset all incident counters.
- Parameters: none

#### `bool unregisterListener(int listener_id)`
- Source: `include/ingestion/ingestion_diagnostic_emitter.h`:201
- Brief: Unregister a previously registered listener.
- Parameters:
  - `listener_id` (int): ID returned by registerListener()
- Return: true if the listener was found and removed
- Details: listener_id ID returned by registerListener() true if the listener was found and removed

#### `~DiagnosticEmitter()=default`
- Source: `include/ingestion/ingestion_diagnostic_emitter.h`:172
- Brief: n/a
- Parameters: none

### themis::ingestion::DiagnosticIncident

#### `std::string toJson() const`
- Source: `include/ingestion/ingestion_diagnostic_emitter.h`:116
- Brief: Serialize incident to JSON.
- Parameters: none

### themis::ingestion::DocumentStoreSinkAdapter

#### `DocumentStoreSinkAdapter(std::shared_ptr< themis::document::IDocumentStore > store)`
- Source: `include/ingestion/ingestion_sinks.h`:392
- Brief: Construct adapter around an existing IDocumentStore.
- Parameters:
  - `store` (std::shared_ptr< themis::document::IDocumentStore >): Backing store (must not be nullptr).
- Throws:
  - std::invalid_argument: when store is nullptr.
- Details: store Backing store (must not be nullptr). std::invalid_argument when store is nullptr.

#### `std::size_t documentCount() const override`
- Source: `include/ingestion/ingestion_sinks.h`:397
- Brief: Returns the number of documents written.
- Parameters: none

#### `nlohmann::json serialise(const BaseEntitySet &es)`
- Source: `include/ingestion/ingestion_sinks.h`:408
- Brief: Serialise a BaseEntitySet to a JSON body for the document store.
- Parameters:
  - `es` (const BaseEntitySet &): Input parameter.
- Return: Return value.
- Details: Serialise. es Input parameter. Return value. Calls: nlohmann::json::array(), std::move(), push_back(), find(), end().

#### `const themis::document::IDocumentStore & store() const`
- Source: `include/ingestion/ingestion_sinks.h`:400
- Brief: Access the underlying store for inspection.
- Parameters: none

#### `Result< std::string > writeDocument(const BaseEntitySet &entity_set, const std::string &collection) override`
- Source: `include/ingestion/ingestion_sinks.h`:395
- Brief: Write Document.
- Parameters:
  - `entity_set` (const BaseEntitySet &): Input parameter.
  - `collection` (const std::string &): Input parameter.
- Return: Return value.
- Details: entity_set Input parameter. collection Input parameter. Return value.

### themis::ingestion::DocumentValidationResult

#### `DocumentValidationResult()=default`
- Source: `include/ingestion/ingestion_manager.h`:368
- Brief: n/a
- Parameters: none

#### `void addViolation(const std::string &field, const std::string &message)`
- Source: `include/ingestion/ingestion_manager.h`:371
- Brief: Add a violation and mark the result invalid.
- Parameters:
  - `field` (const std::string &): n/a
  - `message` (const std::string &): n/a

#### `std::string summary() const`
- Source: `include/ingestion/ingestion_manager.h`:377
- Brief: Return all violation messages joined by "; ".
- Parameters: none

### themis::ingestion::DocumentValidationViolation

#### `DocumentValidationViolation()=default`
- Source: `include/ingestion/ingestion_manager.h`:356
- Brief: n/a
- Parameters: none

#### `DocumentValidationViolation(const std::string &f, const std::string &m)`
- Source: `include/ingestion/ingestion_manager.h`:357
- Brief: n/a
- Parameters:
  - `f` (const std::string &): n/a
  - `m` (const std::string &): n/a

### themis::ingestion::EmbeddingMetadata

#### `EmbeddingMetadata from_json(const nlohmann::json &j)`
- Source: `include/ingestion/reindex_decision_engine.h`:48
- Brief: Load from JSON for RocksDB retrieval.
- Parameters:
  - `j` (const nlohmann::json &): JSON object to parse.
- Return: Deserialized EmbeddingMetadata.
- Details: j JSON object to parse. Deserialized EmbeddingMetadata.

#### `nlohmann::json to_json() const`
- Source: `include/ingestion/reindex_decision_engine.h`:41
- Brief: Convert to JSON for RocksDB persistence.
- Parameters: none
- Return: JSON object with all EmbeddingMetadata fields.
- Details: JSON object with all EmbeddingMetadata fields.

### themis::ingestion::EntityNormalizer

#### `EntityNormalizer(EntityNormalizerConfig cfg={})`
- Source: `include/ingestion/entity_assembler.h`:76
- Brief: n/a
- Parameters:
  - `cfg` (EntityNormalizerConfig): n/a

#### `std::string canonicalId(const BaseEntity &ent, const std::string &file_id, std::size_t seq=0) const`
- Source: `include/ingestion/entity_assembler.h`:99
- Brief: Compute a canonical ID for a single entity.
- Parameters:
  - `ent` (const BaseEntity &): Entity to compute the ID for.
  - `file_id` (const std::string &): SHA-256 of the originating file.
  - `seq` (std::size_t): Sequence number within the file (for CHUNK types).
- Details: Does NOT modify the entity; the caller must assign the result. ent Entity to compute the ID for. file_id SHA-256 of the originating file. seq Sequence number within the file (for CHUNK types).

#### `void normalize(ExtractionContext &ctx) const`
- Source: `include/ingestion/entity_assembler.h`:88
- Brief: Normalise and deduplicate ctx.entities in-place.
- Parameters:
  - `ctx` (ExtractionContext &): Extraction context whose entities vector is modified.
- Details: Steps: Assign canonical IDs to entities that lack them. Filter by min_confidence. Deduplicate by canonical ID (if configured). ctx Extraction context whose entities vector is modified.

#### `std::unordered_map< std::string, std::string > parseLegalRef(const std::string &text) const`
- Source: `include/ingestion/entity_assembler.h`:109
- Brief: n/a
- Parameters:
  - `text` (const std::string &): n/a
- Details: Extract law abbreviation and section from a legal norm text. Returns {"abbr": "BImSchG", "section": "4", "abs": "1"} or empty map.

#### `std::string shortHash(const std::string &s)`
- Source: `include/ingestion/entity_assembler.h`:115
- Brief: FNV-1a 32-bit hash of a string (for non-legal entity IDs).
- Parameters:
  - `s` (const std::string &): Input parameter.
- Return: Return value.
- Details: static s Input parameter. Return value. Calls: std::setw(), std::setfill(), str().

#### `std::string toIdToken(const std::string &s)`
- Source: `include/ingestion/entity_assembler.h`:112
- Brief: Normalise a string for use in IDs (replace spaces/special chars with _).
- Parameters:
  - `s` (const std::string &): Input parameter.
- Return: Return value.
- Details: static s Input parameter. Return value. Calls: reserve(), size(), std::isalnum(), push_back(), std::tolower(), empty(), back(), pop_back().

### themis::ingestion::ErrorContext

#### `void addNested(const ErrorContext &nested)`
- Source: `include/ingestion/ingestion_error_contract.h`:249
- Brief: Add a nested error context (for cascading errors).
- Parameters:
  - `nested` (const ErrorContext &): Error context to nest
- Details: nested Error context to nest

#### `std::string toJson() const`
- Source: `include/ingestion/ingestion_error_contract.h`:243
- Brief: Serialize error context to JSON.
- Parameters: none
- Return: JSON string representation
- Details: JSON string representation

### themis::ingestion::ExtractedEntity

#### `ExtractedEntity()`
- Source: `include/ingestion/deontic_extractor.h`:106
- Brief: n/a
- Parameters: none

#### `ExtractedEntity(std::string type_, std::string value_, std::string text_, double conf=1.0)`
- Source: `include/ingestion/deontic_extractor.h`:107
- Brief: n/a
- Parameters:
  - `type_` (std::string): n/a
  - `value_` (std::string): n/a
  - `text_` (std::string): n/a
  - `conf` (double): n/a

### themis::ingestion::ExtractionContext

#### `const std::string & extraOr(const std::string &key, const std::string &default_val) const`
- Source: `include/ingestion/extraction_context.h`:177
- Brief: Returns the extra value for key, or default_val when absent.
- Parameters:
  - `key` (const std::string &): n/a
  - `default_val` (const std::string &): n/a

#### `bool hasChunks() const`
- Source: `include/ingestion/extraction_context.h`:159
- Brief: Returns true when at least one chunk was produced.
- Parameters: none

#### `bool hasEmbeddings() const`
- Source: `include/ingestion/extraction_context.h`:165
- Brief: Returns true when at least one embedding was produced.
- Parameters: none

#### `bool hasEntities() const`
- Source: `include/ingestion/extraction_context.h`:162
- Brief: Returns true when at least one entity was extracted.
- Parameters: none

#### `bool hasGeoFeatures() const`
- Source: `include/ingestion/extraction_context.h`:171
- Brief: Returns true when at least one geo feature was extracted.
- Parameters: none

#### `bool hasTableRows() const`
- Source: `include/ingestion/extraction_context.h`:174
- Brief: Returns true when at least one table row was extracted.
- Parameters: none

#### `bool hasTensorCores() const`
- Source: `include/ingestion/extraction_context.h`:168
- Brief: Returns true when at least one TT-core record was produced.
- Parameters: none

#### `bool hasText() const`
- Source: `include/ingestion/extraction_context.h`:156
- Brief: Returns true when raw_text is non-empty.
- Parameters: none

### themis::ingestion::FileFilter

#### `FileFilter()=default`
- Source: `include/ingestion/filesystem_ingester.h`:130
- Brief: n/a
- Parameters: none

### themis::ingestion::FileManifest

#### `const std::string & exifOr(const std::string &key, const std::string &default_val) const`
- Source: `include/ingestion/file_manifest.h`:91
- Brief: Returns the EXIF value for key, or default_val when absent.
- Parameters:
  - `key` (const std::string &): n/a
  - `default_val` (const std::string &): n/a

#### `bool hasKnownFormat() const`
- Source: `include/ingestion/file_manifest.h`:85
- Brief: Returns true when the file has a known (non-UNKNOWN) format.
- Parameters: none

#### `bool hasMime() const`
- Source: `include/ingestion/file_manifest.h`:88
- Brief: Returns true when the MIME type is set (non-empty).
- Parameters: none

### themis::ingestion::FilePattern

#### `bool matches(const std::string &mime, const std::string &filename) const`
- Source: `include/ingestion/workflow_engine.h`:52
- Brief: Returns true when the file described by the arguments matches.
- Parameters:
  - `mime` (const std::string &): n/a
  - `filename` (const std::string &): n/a

### themis::ingestion::FileSystemIngester

#### `FileSystemIngester()`
- Source: `include/ingestion/filesystem_ingester.h`:180
- Brief: Construct filesystem ingester.
- Parameters: none

#### `FileSystemIngester(const FileSystemIngester &)=delete`
- Source: `include/ingestion/filesystem_ingester.h`:185
- Brief: n/a
- Parameters:
  - `<unnamed>` (const FileSystemIngester &): n/a

#### `size_t getDocumentCount() const override`
- Source: `include/ingestion/filesystem_ingester.h`:210
- Brief: Get total number of documents matching filter.
- Parameters: none
- Return: Document count
- Details: Document count

#### `IngestionStats ingest(const std::string &target_collection, ProgressCallback progress_callback) override`
- Source: `include/ingestion/filesystem_ingester.h`:218
- Brief: Ingest documents from filesystem.
- Parameters:
  - `target_collection` (const std::string &): Input parameter.
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Ingestion statistics
- Details: Ingest. target_collection Target collection in ThemisDB progress_callback Optional progress callback Ingestion statistics target_collection Input parameter. progress_callback Input parameter. Return value. Implements ingest without additional internal calls.

#### `bool initialize(const SourceConfig &config) override`
- Source: `include/ingestion/filesystem_ingester.h`:198
- Brief: Initialize ingester with configuration.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: true if initialization successful
- Details: Initialize. config Source configuration with: location: filesystem path (directory or file) options["format"]: file format (auto/pdf/docx/txt/html/xml/json) options["ocr_enabled"]: "true" to enable OCR options["ocr_language"]: Tesseract language codes options["recursive"]: "true" to scan subdirectories true if initialization successful config Input parameter. True when the operation succeeds. Implements initialize without additional internal calls.

#### `bool isAvailable() const override`
- Source: `include/ingestion/filesystem_ingester.h`:204
- Brief: Check if filesystem path is accessible.
- Parameters: none
- Return: true if path exists and is readable
- Details: true if path exists and is readable

#### `FileSystemIngester & operator=(const FileSystemIngester &)=delete`
- Source: `include/ingestion/filesystem_ingester.h`:186
- Brief: n/a
- Parameters:
  - `<unnamed>` (const FileSystemIngester &): n/a

#### `void setBinaryConverter(const BinaryConverter &config)`
- Source: `include/ingestion/filesystem_ingester.h`:254
- Brief: Set external binary-format converter paths.
- Parameters:
  - `config` (const BinaryConverter &): Input parameter.
- Details: Set Binary Converter. When configured, PDF and DOCX files are converted to plain text by spawning the specified command-line tools. An empty converter path disables conversion for that format and the file is silently skipped. config Converter paths and detection settings config Input parameter. Implements setBinaryConverter without additional internal calls.

#### `void setDocumentValidator(DocumentValidatorFn validator) override`
- Source: `include/ingestion/filesystem_ingester.h`:265
- Brief: Inject a per-document validator called before each write.
- Parameters:
  - `validator` (DocumentValidatorFn): Input parameter.
- Details: Set Document Validator. When set, the validator is called for every extracted document. Documents that fail validation are counted as failed (not processed). Pass an empty DocumentValidatorFn to remove a previously set validator. validator Validator callback; empty = disable validator Input parameter. Calls: std::move().

#### `void setExtractedDocumentPublisher(ExtractedDocumentPublisher publisher)`
- Source: `include/ingestion/filesystem_ingester.h`:278
- Brief: Inject workflow-and-sink publication for extracted documents.
- Parameters:
  - `publisher` (ExtractedDocumentPublisher): Synchronous item publisher; empty disables publication.
- Details: When configured, each non-empty extracted item is counted as processed only after the handler succeeds. Empty extraction and handler failure become per-file failures. An empty handler restores the connector's existing standalone counting behavior; manager-owned publication configuration must never use that mode. publisher Synchronous item publisher; empty disables publication.

#### `void setFileFilter(const FileFilter &filter)`
- Source: `include/ingestion/filesystem_ingester.h`:231
- Brief: Set file filter.
- Parameters:
  - `filter` (const FileFilter &): Input parameter.
- Details: Set File Filter. filter File filter settings filter Input parameter. Implements setFileFilter without additional internal calls.

#### `void setFileFormat(FileFormat format)`
- Source: `include/ingestion/filesystem_ingester.h`:237
- Brief: Set file format for processing.
- Parameters:
  - `format` (FileFormat): Input parameter.
- Details: Set File Format. format Target file format (AUTO = auto-detect) format Input parameter. Implements setFileFormat without additional internal calls.

#### `void setMetadataExtraction(bool enabled)`
- Source: `include/ingestion/filesystem_ingester.h`:243
- Brief: Enable/disable metadata extraction.
- Parameters:
  - `enabled` (bool): Input parameter.
- Details: Set Metadata Extraction. enabled Whether to extract file metadata (author, date, etc.) enabled Input parameter. Implements setMetadataExtraction without additional internal calls.

#### `void setOCRConfig(const OCRConfig &config)`
- Source: `include/ingestion/filesystem_ingester.h`:225
- Brief: Set OCR configuration.
- Parameters:
  - `config` (const OCRConfig &): Input parameter.
- Details: Set OCRConfig. config OCR settings config Input parameter. Implements setOCRConfig without additional internal calls.

#### `~FileSystemIngester() override`
- Source: `include/ingestion/filesystem_ingester.h`:182
- Brief: n/a
- Parameters: none

### themis::ingestion::FileSystemIngester::Impl

#### `Impl()`
- Source: `src/ingestion/filesystem_ingester.cpp`:367
- Brief: n/a
- Parameters: none

#### `std::string extractTextFromFile(const fs::path &file_path, std::string &source_file_id, std::uint64_t &raw_size_bytes)`
- Source: `src/ingestion/filesystem_ingester.cpp`:694
- Brief: Helper: Extract text from file based on format/extension and MIME detection.
- Parameters:
  - `file_path` (const fs::path &): Path to the file.
  - `source_file_id` (std::string &): n/a
  - `raw_size_bytes` (std::uint64_t &): n/a
- Return: Return value.
- Throws:
  - std::runtime_error: if an error occurs.
- Details: file_path Path to the file. Return value. std::runtime_error if an error occurs. Calls: extension(), string(), std::tolower(), file(), std::strerror(), detectBinaryMimeType(), extractPdfWithConverter(), extractDocxWithConverter().

#### `size_t getDocumentCount() const`
- Source: `src/ingestion/filesystem_ingester.cpp`:448
- Brief: n/a
- Parameters: none

#### `IngestionStats ingest(const std::string &target_collection, ProgressCallback progress_callback)`
- Source: `src/ingestion/filesystem_ingester.cpp`:489
- Brief: Ingest.
- Parameters:
  - `target_collection` (const std::string &): Input parameter.
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: target_collection Input parameter. progress_callback Input parameter. Return value. Calls: std::chrono::steady_clock::now(), fs::exists(), addError(), fs::canonical(), fs::is_regular_file(), parent_path(), fs::absolute(), matchesFilter().

#### `bool initialize(const SourceConfig &config)`
- Source: `src/ingestion/filesystem_ingester.cpp`:380
- Brief: Initialize.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: True when the operation succeeds.
- Details: config Input parameter. True when the operation succeeds. Calls: isPathTraversalSafe(), find(), end(), fs::exists().

#### `bool isAvailable() const`
- Source: `src/ingestion/filesystem_ingester.cpp`:444
- Brief: n/a
- Parameters: none

#### `bool matchesFilter(const fs::path &file_path) const`
- Source: `src/ingestion/filesystem_ingester.cpp`:840
- Brief: n/a
- Parameters:
  - `file_path` (const fs::path &): n/a

#### `void setBinaryConverter(const BinaryConverter &config)`
- Source: `src/ingestion/filesystem_ingester.cpp`:817
- Brief: Set Binary Converter.
- Parameters:
  - `config` (const BinaryConverter &): Input parameter.
- Details: config Input parameter. Implements setBinaryConverter without additional internal calls.

#### `void setDocumentValidator(DocumentValidatorFn validator)`
- Source: `src/ingestion/filesystem_ingester.cpp`:826
- Brief: Set Document Validator.
- Parameters:
  - `validator` (DocumentValidatorFn): Input parameter.
- Details: validator Input parameter. Calls: std::move().

#### `void setExtractedDocumentPublisher(FileSystemIngester::ExtractedDocumentPublisher publisher)`
- Source: `src/ingestion/filesystem_ingester.cpp`:834
- Brief: Set Extracted Document Publisher.
- Parameters:
  - `publisher` (FileSystemIngester::ExtractedDocumentPublisher): Synchronous workflow/sink callback.
- Details: publisher Synchronous workflow/sink callback.

#### `void setFileFilter(const FileFilter &filter)`
- Source: `src/ingestion/filesystem_ingester.cpp`:790
- Brief: Set File Filter.
- Parameters:
  - `filter` (const FileFilter &): Input parameter.
- Details: filter Input parameter. Implements setFileFilter without additional internal calls.

#### `void setFileFormat(FileFormat format)`
- Source: `src/ingestion/filesystem_ingester.cpp`:799
- Brief: Set File Format.
- Parameters:
  - `format` (FileFormat): Input parameter.
- Details: format Input parameter. Implements setFileFormat without additional internal calls.

#### `void setMetadataExtraction(bool enabled)`
- Source: `src/ingestion/filesystem_ingester.cpp`:808
- Brief: Set Metadata Extraction.
- Parameters:
  - `enabled` (bool): Input parameter.
- Details: enabled Input parameter. Implements setMetadataExtraction without additional internal calls.

#### `void setOCRConfig(const OCRConfig &config)`
- Source: `src/ingestion/filesystem_ingester.cpp`:781
- Brief: Set OCRConfig.
- Parameters:
  - `config` (const OCRConfig &): Input parameter.
- Details: config Input parameter. Implements setOCRConfig without additional internal calls.

#### `~Impl()=default`
- Source: `src/ingestion/filesystem_ingester.cpp`:372
- Brief: n/a
- Parameters: none

### themis::ingestion::GenericApiConnector

#### `GenericApiConnector()`
- Source: `include/ingestion/api_connector.h`:83
- Brief: n/a
- Parameters: none

#### `GenericApiConnector(const GenericApiConnector &)=delete`
- Source: `include/ingestion/api_connector.h`:87
- Brief: n/a
- Parameters:
  - `<unnamed>` (const GenericApiConnector &): n/a

#### `size_t getDocumentCount() const override`
- Source: `include/ingestion/api_connector.h`:107
- Brief: Estimate the total document count.
- Parameters: none
- Details: Returns the value from a total or count field in the first-page response, or 0 when the API does not expose a total count.

#### `IngestionStats ingest(const std::string &target_collection, ProgressCallback progress_callback) override`
- Source: `include/ingestion/api_connector.h`:115
- Brief: Ingest documents from the API endpoint.
- Parameters:
  - `target_collection` (const std::string &): Input parameter.
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: Ingest. Pages through the endpoint using the configured cursor parameter until no more documents are returned or max_pages is reached. target_collection Input parameter. progress_callback Input parameter. Return value. Implements ingest without additional internal calls.

#### `bool initialize(const SourceConfig &config) override`
- Source: `include/ingestion/api_connector.h`:96
- Brief: Initialize the connector from a source configuration.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: true on success
- Details: Initialize. config Must have type == SourceType::API; location is the base endpoint URL. true on success config Input parameter. True when the operation succeeds. Implements initialize without additional internal calls.

#### `bool isAvailable() const override`
- Source: `include/ingestion/api_connector.h`:99
- Brief: Poll the endpoint to check availability (HTTP 200).
- Parameters: none

#### `GenericApiConnector & operator=(const GenericApiConnector &)=delete`
- Source: `include/ingestion/api_connector.h`:88
- Brief: n/a
- Parameters:
  - `<unnamed>` (const GenericApiConnector &): n/a

#### `void setApiKey(const std::string &key)`
- Source: `include/ingestion/api_connector.h`:121
- Brief: Override the API key (alternative to options["api_key"]).
- Parameters:
  - `key` (const std::string &): Input parameter.
- Details: Set Api Key. key Input parameter. Implements setApiKey without additional internal calls.

#### `void setCursorResponseField(const std::string &field)`
- Source: `include/ingestion/api_connector.h`:151
- Brief: Set the JSON response field that contains the next-page cursor.
- Parameters:
  - `field` (const std::string &): Input parameter.
- Details: Set Cursor Response Field. Only relevant in PaginationMode::CURSOR. Equivalent to setting options["cursor_response_field"] in the source config. field JSON key name (e.g. "next_cursor", "next_page_token") field Input parameter. Implements setCursorResponseField without additional internal calls.

#### `void setDocumentValidator(DocumentValidatorFn validator) override`
- Source: `include/ingestion/api_connector.h`:200
- Brief: Inject a per-document validator called before each write.
- Parameters:
  - `validator` (DocumentValidatorFn): Input parameter.
- Details: Set Document Validator. When set, the validator is called for every document fetched from the API. Documents that fail validation are counted as failed (not processed). Pass an empty DocumentValidatorFn to remove a previously set validator. validator Validator callback; empty = disable validator Input parameter. Calls: std::move().

#### `void setHttpGetForTesting(ApiHttpGetFn fn)`
- Source: `include/ingestion/api_connector.h`:160
- Brief: Inject a mock HTTP GET function (for unit testing only).
- Parameters:
  - `fn` (ApiHttpGetFn): Input parameter.
- Details: Set Http Get For Testing. When set, every HTTP GET that would normally be performed via libcurl is replaced by a call to fn. Pass an empty ApiHttpGetFn{} to restore the real libcurl implementation. fn Input parameter. Calls: std::move().

#### `void setHttpPostForTesting(ApiHttpPostFn fn)`
- Source: `include/ingestion/api_connector.h`:189
- Brief: Inject a mock HTTP POST function for OAuth token refresh (unit testing only).
- Parameters:
  - `fn` (ApiHttpPostFn): Input parameter.
- Details: Set Http Post For Testing. When set, every token-refresh POST that would normally be performed via libcurl is replaced by a call to fn. The function receives the token endpoint URL and the URL-encoded form body, and returns {status_code, response_body}. Pass an empty ApiHttpPostFn{} to restore the real libcurl path. fn Input parameter. Calls: std::move().

#### `void setOAuthConfig(const OAuthConfig &config)`
- Source: `include/ingestion/api_connector.h`:177
- Brief: Configure OAuth 2.0 token refresh for this connector.
- Parameters:
  - `config` (const OAuthConfig &): Input parameter.
- Details: Set OAuth Config. When set, the connector will automatically attempt a token refresh (RFC 6749 §6) upon receiving HTTP 401. The refreshed access token is cached inside the connector and used for all subsequent requests in the same ingestion run. config.access_token is used immediately as the Bearer token; if it is empty, the static api_key (set via setApiKey() or options["api_key"]) is used instead until the first refresh. config OAuth configuration including token endpoint, client credentials, and the refresh token. config Input parameter. Implements setOAuthConfig without additional internal calls.

#### `void setPageSize(size_t page_size)`
- Source: `include/ingestion/api_connector.h`:126
- Brief: Override the page size (alternative to options["page_size"]).
- Parameters:
  - `page_size` (size_t): Input parameter.
- Details: Set Page Size. page_size Input parameter. Implements setPageSize without additional internal calls.

#### `void setPaginationMode(PaginationMode mode)`
- Source: `include/ingestion/api_connector.h`:141
- Brief: Override the pagination mode.
- Parameters:
  - `mode` (PaginationMode): Input parameter.
- Details: Set Pagination Mode. Equivalent to setting options["pagination_mode"] in the source config. Must be called after initialize() to take effect. mode PaginationMode::OFFSET (default) or PaginationMode::CURSOR mode Input parameter. Implements setPaginationMode without additional internal calls.

#### `void setRetryConfig(const RetryConfig &config)`
- Source: `include/ingestion/api_connector.h`:131
- Brief: Configure retry and timeout behaviour.
- Parameters:
  - `config` (const RetryConfig &): Input parameter.
- Details: Set Retry Config. config Input parameter. Implements setRetryConfig without additional internal calls.

#### `~GenericApiConnector() override`
- Source: `include/ingestion/api_connector.h`:84
- Brief: n/a
- Parameters: none

### themis::ingestion::GenericApiConnector::Impl

#### `Impl()`
- Source: `src/ingestion/api_connector.cpp`:308
- Brief: n/a
- Parameters: none

#### `std::string buildAuthHeader() const`
- Source: `src/ingestion/api_connector.cpp`:650
- Brief: n/a
- Parameters: none

#### `size_t getDocumentCount() const`
- Source: `src/ingestion/api_connector.cpp`:400
- Brief: n/a
- Parameters: none

#### `ApiHttpResponse httpGet(const std::string &url, const std::string &auth, int timeout_ms) const`
- Source: `src/ingestion/api_connector.cpp`:363
- Brief: n/a
- Parameters:
  - `url` (const std::string &): n/a
  - `auth` (const std::string &): n/a
  - `timeout_ms` (int): n/a

#### `ApiHttpResponse httpPost(const std::string &url, const std::string &body, int timeout_ms) const`
- Source: `src/ingestion/api_connector.cpp`:376
- Brief: n/a
- Parameters:
  - `url` (const std::string &): n/a
  - `body` (const std::string &): n/a
  - `timeout_ms` (int): n/a

#### `IngestionStats ingest(const std::string &, ProgressCallback progress_callback)`
- Source: `src/ingestion/api_connector.cpp`:428
- Brief: Ingest.
- Parameters:
  - `<unnamed>` (const std::string &): n/a
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: param Input parameter. progress_callback Input parameter. Return value. Calls: std::chrono::steady_clock::now(), empty(), addError(), httpGet(), find(), std::to_string(), apiGetWithRetry(), buildAuthHeader().

#### `bool initialize(const SourceConfig &config)`
- Source: `src/ingestion/api_connector.cpp`:318
- Brief: Initialize.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: True when the operation succeeds.
- Details: config Input parameter. True when the operation succeeds. Calls: find(), end(), opt(), std::stoul(), empty().

#### `bool isAvailable() const`
- Source: `src/ingestion/api_connector.cpp`:388
- Brief: n/a
- Parameters: none

#### `bool refreshOAuthToken(int timeout_ms)`
- Source: `src/ingestion/api_connector.cpp`:683
- Brief: Attempt an OAuth 2.
- Parameters:
  - `timeout_ms` (int): Input parameter.
- Return: True when the operation succeeds.
- Details: timeout_ms Input parameter. True when the operation succeeds. 0 token refresh (RFC 6749 §6). Returns true and updates oauth_config_.access_token on success. Calls: urlEncode(), empty(), httpPost(), jsonExtractStringValue(), std::move().

#### `void setApiKey(const std::string &key)`
- Source: `src/ingestion/api_connector.cpp`:599
- Brief: Set Api Key.
- Parameters:
  - `key` (const std::string &): Input parameter.
- Details: key Input parameter. Implements setApiKey without additional internal calls.

#### `void setCursorResponseField(const std::string &f)`
- Source: `src/ingestion/api_connector.cpp`:623
- Brief: Set Cursor Response Field.
- Parameters:
  - `f` (const std::string &): Input parameter.
- Details: f Input parameter. Implements setCursorResponseField without additional internal calls.

#### `void setDocumentValidator(DocumentValidatorFn v)`
- Source: `src/ingestion/api_connector.cpp`:647
- Brief: Set Document Validator.
- Parameters:
  - `v` (DocumentValidatorFn): Input parameter.
- Details: v Input parameter. Calls: std::move().

#### `void setHttpGetForTesting(ApiHttpGetFn fn)`
- Source: `src/ingestion/api_connector.cpp`:629
- Brief: Set Http Get For Testing.
- Parameters:
  - `fn` (ApiHttpGetFn): Input parameter.
- Details: fn Input parameter. Calls: std::move().

#### `void setHttpPostForTesting(ApiHttpPostFn fn)`
- Source: `src/ingestion/api_connector.cpp`:641
- Brief: Set Http Post For Testing.
- Parameters:
  - `fn` (ApiHttpPostFn): Input parameter.
- Details: fn Input parameter. Calls: std::move().

#### `void setOAuthConfig(const OAuthConfig &c)`
- Source: `src/ingestion/api_connector.cpp`:635
- Brief: Set OAuth Config.
- Parameters:
  - `c` (const OAuthConfig &): Input parameter.
- Details: c Input parameter. Implements setOAuthConfig without additional internal calls.

#### `void setPageSize(size_t ps)`
- Source: `src/ingestion/api_connector.cpp`:605
- Brief: Set Page Size.
- Parameters:
  - `ps` (size_t): Input parameter.
- Details: ps Input parameter. Implements setPageSize without additional internal calls.

#### `void setPaginationMode(PaginationMode m)`
- Source: `src/ingestion/api_connector.cpp`:617
- Brief: Set Pagination Mode.
- Parameters:
  - `m` (PaginationMode): Input parameter.
- Details: m Input parameter. Implements setPaginationMode without additional internal calls.

#### `void setRetryConfig(const RetryConfig &c)`
- Source: `src/ingestion/api_connector.cpp`:611
- Brief: Set Retry Config.
- Parameters:
  - `c` (const RetryConfig &): Input parameter.
- Details: c Input parameter. Implements setRetryConfig without additional internal calls.

#### `std::string urlEncode(const std::string &value)`
- Source: `src/ingestion/api_connector.cpp`:663
- Brief: Percent-encode a string for use in an application/x-www-form-urlencoded body.
- Parameters:
  - `value` (const std::string &): Input parameter.
- Return: Return value.
- Details: value Input parameter. Return value. Calls: std::isalnum(), std::snprintf().

#### `~Impl()=default`
- Source: `src/ingestion/api_connector.cpp`:310
- Brief: n/a
- Parameters: none

### themis::ingestion::GesetzNode

#### `void traverse(std::function< void(const GesetzNode &, int depth)> fn, int depth=0) const`
- Source: `include/ingestion/legal_domain.h`:51
- Brief: Depth-first traversal helper.
- Parameters:
  - `fn` (std::function< void(const GesetzNode &, int depth)>): n/a
  - `depth` (int): n/a

### themis::ingestion::GesetzParser

#### `GesetzParser()=default`
- Source: `include/ingestion/legal_domain.h`:77
- Brief: n/a
- Parameters: none

#### `std::vector< GesetzNode > extractParagraphs(const std::string &text) const`
- Source: `include/ingestion/legal_domain.h`:94
- Brief: Extract all §-paragraphs from a text block as a flat list.
- Parameters:
  - `text` (const std::string &): n/a
- Details: Faster than a full hierarchy parse when only paragraph texts are needed.

#### `std::vector< std::pair< std::size_t, GesetzNode > > extractParagraphsWithOffsets(const std::string &text) const`
- Source: `include/ingestion/legal_domain.h`:110
- Brief: Extract §-paragraphs together with their byte-offset in the source text.
- Parameters:
  - `text` (const std::string &): n/a
- Details: Returns pairs of (match_start_offset, GesetzNode) so that parse() can assign each paragraph to the correct Teil section based on relative position.

#### `Result< GesetzHierarchy > parse(const std::string &text, const std::string &norm_abbreviation="") const`
- Source: `include/ingestion/legal_domain.h`:86
- Brief: Parse a full statute text into a hierarchy.
- Parameters:
  - `text` (const std::string &): Raw text of the statute.
  - `norm_abbreviation` (const std::string &): Optional short name (e.g. "BImSchG").
- Return: Hierarchy on success.
- Details: text Raw text of the statute. norm_abbreviation Optional short name (e.g. "BImSchG"). Hierarchy on success.

#### `std::vector< BaseEntity > toEntities(const GesetzHierarchy &hierarchy) const`
- Source: `include/ingestion/legal_domain.h`:100
- Brief: Convert a GesetzHierarchy into a flat list of BaseEntitys using canonical IDs (law:<norm>:§<n>:Abs<m>).
- Parameters:
  - `hierarchy` (const GesetzHierarchy &): n/a

### themis::ingestion::GraphStoreSinkAdapter

#### `GraphStoreSinkAdapter(std::shared_ptr< themis::RocksDBWrapper > db, std::shared_ptr< themis::GraphIndexManager > graph_index, std::string node_key_prefix="ingestion:graph:node:")`
- Source: `include/ingestion/ingestion_sinks.h`:419
- Brief: n/a
- Parameters:
  - `db` (std::shared_ptr< themis::RocksDBWrapper >): n/a
  - `graph_index` (std::shared_ptr< themis::GraphIndexManager >): n/a
  - `node_key_prefix` (std::string): n/a

#### `std::size_t edgeCount() const override`
- Source: `include/ingestion/ingestion_sinks.h`:426
- Brief: Returns the number of edges currently stored.
- Parameters: none

#### `std::size_t nodeCount() const override`
- Source: `include/ingestion/ingestion_sinks.h`:425
- Brief: Returns the number of nodes currently stored.
- Parameters: none

#### `Result< void > writeEntities(const std::vector< BaseEntity > &nodes) override`
- Source: `include/ingestion/ingestion_sinks.h`:423
- Brief: Write Entities.
- Parameters:
  - `nodes` (const std::vector< BaseEntity > &): Input parameter.
- Return: Return value.
- Details: nodes Input parameter. Return value. Calls: lock(), toStorageNode(), put(), serialize(), tl::make_unexpected(), Error(), insert().

#### `Result< void > writeRelations(const std::vector< EntityRelation > &edges) override`
- Source: `include/ingestion/ingestion_sinks.h`:424
- Brief: Write Relations.
- Parameters:
  - `edges` (const std::vector< EntityRelation > &): Input parameter.
- Return: Return value.
- Details: edges Input parameter. Return value. Calls: lock(), addEdge(), toStorageEdge(), tl::make_unexpected(), Error(), insert(), std::to_string().

### themis::ingestion::HuggingFaceConnector

#### `HuggingFaceConnector()`
- Source: `include/ingestion/huggingface_connector.h`:46
- Brief: Construct HuggingFace connector.
- Parameters: none

#### `HuggingFaceConnector(const HuggingFaceConnector &)=delete`
- Source: `include/ingestion/huggingface_connector.h`:51
- Brief: n/a
- Parameters:
  - `<unnamed>` (const HuggingFaceConnector &): n/a

#### `size_t getDocumentCount() const override`
- Source: `include/ingestion/huggingface_connector.h`:76
- Brief: Get total number of documents in dataset.
- Parameters: none
- Return: Document count (may require pre-loading metadata)
- Details: Document count (may require pre-loading metadata)

#### `IngestionStats ingest(const std::string &target_collection, ProgressCallback progress_callback) override`
- Source: `include/ingestion/huggingface_connector.h`:84
- Brief: Ingest documents from HuggingFace dataset.
- Parameters:
  - `target_collection` (const std::string &): Input parameter.
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Ingestion statistics
- Details: Ingest. target_collection Target collection in ThemisDB progress_callback Optional progress callback Ingestion statistics target_collection Input parameter. progress_callback Input parameter. Return value. Implements ingest without additional internal calls.

#### `bool initialize(const SourceConfig &config) override`
- Source: `include/ingestion/huggingface_connector.h`:64
- Brief: Initialize connector with configuration.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: true if initialization successful
- Details: Gap 8 (AI_ML_IMPACT_ASSESSMENT. config Source configuration with: location: dataset name (e.g., "lexlms/ger_legal_data") options["split"]: dataset split (train/test/validation) options["streaming"]: "true" for streaming mode options["token"]: HuggingFace API token (optional) options["revision"]: dataset revision/branch (optional) true if initialization successful config Input parameter. True when the operation succeeds. md §7 — Severity: Medium/S1) — implemented 2026-04-21. The data classification gate is performed inside initialize() by calling ModelGovernancePolicy::checkExportPermission() with purpose="DATA_INGESTION" when an ingestion policy has been injected via setIngestionPolicy(). When no policy is set (nullptr), a WARN is logged and the gate is bypassed (degraded mode) to preserve backward compatibility with existing connectors. Tracked: src/ingestion/FUTURE_ENHANCEMENTS.md §"Data Classification Gate for External Connectors" Calls: hasIngestionPolicy(), find(), end(), checkIngestionPermission(), THEMIS_ERROR(), THEMIS_INFO(), THEMIS_WARN().

#### `bool isAvailable() const override`
- Source: `include/ingestion/huggingface_connector.h`:70
- Brief: Check if HuggingFace Hub is accessible.
- Parameters: none
- Return: true if dataset can be accessed
- Details: true if dataset can be accessed

#### `HuggingFaceConnector & operator=(const HuggingFaceConnector &)=delete`
- Source: `include/ingestion/huggingface_connector.h`:52
- Brief: n/a
- Parameters:
  - `<unnamed>` (const HuggingFaceConnector &): n/a

#### `void setApiToken(const std::string &token)`
- Source: `include/ingestion/huggingface_connector.h`:91
- Brief: Set API token for authenticated access.
- Parameters:
  - `token` (const std::string &): Input parameter.
- Details: Set Api Token. token HuggingFace API token token Input parameter. Implements setApiToken without additional internal calls.

#### `void setBatchSize(size_t batch_size)`
- Source: `include/ingestion/huggingface_connector.h`:97
- Brief: Set batch size for ingestion.
- Parameters:
  - `batch_size` (size_t): Input parameter.
- Details: Set Batch Size. batch_size Number of documents to process per batch batch_size Input parameter. Implements setBatchSize without additional internal calls.

#### `void setDocumentValidator(DocumentValidatorFn validator) override`
- Source: `include/ingestion/huggingface_connector.h`:161
- Brief: Inject a per-document validator called before each write.
- Parameters:
  - `validator` (DocumentValidatorFn): Input parameter.
- Details: Set Document Validator. When set, the validator is called for every document counted in a streaming chunk. Documents that fail validation are counted as failed (not processed). Pass an empty DocumentValidatorFn to remove a previously set validator. validator Validator callback; empty = disable validator Input parameter. Calls: std::move().

#### `void setHttpGetForTesting(ApiHttpGetFn fn)`
- Source: `include/ingestion/huggingface_connector.h`:137
- Brief: Inject a mock HTTP GET function for dataset API calls (unit testing only).
- Parameters:
  - `fn` (ApiHttpGetFn): Input parameter.
- Details: Set Http Get For Testing. When set, every HTTP GET that would normally be performed via libcurl is replaced by a call to fn. The function receives the URL and the Bearer token, and returns {status_code, response_body}. Pass an empty ApiHttpGetFn{} to restore the real libcurl path. fn Input parameter. Calls: std::move().

#### `void setHttpPostForTesting(ApiHttpPostFn fn)`
- Source: `include/ingestion/huggingface_connector.h`:149
- Brief: Inject a mock HTTP POST function for OAuth token refresh (unit testing only).
- Parameters:
  - `fn` (ApiHttpPostFn): Input parameter.
- Details: Set Http Post For Testing. When set, every token-refresh POST that would normally be performed via libcurl is replaced by a call to fn. The function receives the token endpoint URL and the URL-encoded form body, and returns {status_code, response_body}. Pass an empty ApiHttpPostFn{} to restore the real libcurl path. fn Input parameter. Calls: std::move().

#### `void setIngestionPolicy(std::shared_ptr< governance::ModelGovernancePolicy > policy)`
- Source: `include/ingestion/huggingface_connector.h`:174
- Brief: Set the governance policy for data classification checks.
- Parameters:
  - `policy` (std::shared_ptr< governance::ModelGovernancePolicy >): Input parameter.
- Details: Set Ingestion Policy. When set, initialize() calls policy->checkExportPermission() with purpose="DATA_INGESTION" before accepting the configuration. If the decision is DENY, initialize() returns false and logs the denial reason. When policy is nullptr, the classification gate is bypassed and a WARN is logged (Gap 8 degraded mode — AI_ML_IMPACT_ASSESSMENT.md §7). policy Governance policy to consult; may be nullptr. policy Input parameter.

#### `void setOAuthConfig(const OAuthConfig &config)`
- Source: `include/ingestion/huggingface_connector.h`:126
- Brief: Configure OAuth 2.0 token refresh for this connector.
- Parameters:
  - `config` (const OAuthConfig &): Input parameter.
- Details: Set OAuth Config. When set, the connector automatically attempts a token refresh (RFC 6749 §6) upon receiving HTTP 401 from the HuggingFace Hub API. The refreshed access token is cached inside the connector and used for all subsequent requests in the same ingestion run. config.access_token is used immediately as the Bearer token; if it is empty, the static API token (set via setApiToken() or options["token"]) is used until the first refresh. config OAuth configuration including token endpoint, client credentials, and the refresh token. config Input parameter. Implements setOAuthConfig without additional internal calls.

#### `void setRetryConfig(const RetryConfig &config)`
- Source: `include/ingestion/huggingface_connector.h`:109
- Brief: Configure retry and timeout behaviour.
- Parameters:
  - `config` (const RetryConfig &): Input parameter.
- Details: Set Retry Config. config Retry settings (attempts, back-off, timeout) config Input parameter. Implements setRetryConfig without additional internal calls.

#### `void setStreamingMode(bool enabled)`
- Source: `include/ingestion/huggingface_connector.h`:103
- Brief: Enable/disable streaming mode.
- Parameters:
  - `enabled` (bool): Input parameter.
- Details: Set Streaming Mode. enabled Whether to use streaming (recommended for large datasets) enabled Input parameter. Implements setStreamingMode without additional internal calls.

#### `~HuggingFaceConnector() override`
- Source: `include/ingestion/huggingface_connector.h`:48
- Brief: n/a
- Parameters: none

### themis::ingestion::HuggingFaceConnector::Impl

#### `Impl()`
- Source: `src/ingestion/huggingface_connector.cpp`:288
- Brief: n/a
- Parameters: none

#### `std::string buildAuthToken() const`
- Source: `src/ingestion/huggingface_connector.cpp`:439
- Brief: n/a
- Parameters: none

#### `governance::ModelGovernanceDecision checkIngestionPermission(const governance::ModelTrainingExportRequest &req) const`
- Source: `src/ingestion/huggingface_connector.cpp`:762
- Brief: n/a
- Parameters:
  - `req` (const governance::ModelTrainingExportRequest &): n/a

#### `size_t getDocumentCount() const`
- Source: `src/ingestion/huggingface_connector.cpp`:358
- Brief: n/a
- Parameters: none

#### `bool hasIngestionPolicy() const`
- Source: `src/ingestion/huggingface_connector.cpp`:760
- Brief: n/a
- Parameters: none

#### `HttpResponse httpGet(const std::string &url, const std::string &auth_token, int timeout_ms) const`
- Source: `src/ingestion/huggingface_connector.cpp`:445
- Brief: n/a
- Parameters:
  - `url` (const std::string &): n/a
  - `auth_token` (const std::string &): n/a
  - `timeout_ms` (int): n/a

#### `HttpResponse httpPost(const std::string &url, const std::string &body, int timeout_ms) const`
- Source: `src/ingestion/huggingface_connector.cpp`:458
- Brief: n/a
- Parameters:
  - `url` (const std::string &): n/a
  - `body` (const std::string &): n/a
  - `timeout_ms` (int): n/a

#### `IngestionStats ingest(const std::string &target_collection, ProgressCallback progress_callback)`
- Source: `src/ingestion/huggingface_connector.cpp`:396
- Brief: Ingest.
- Parameters:
  - `target_collection` (const std::string &): Input parameter.
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: target_collection Input parameter. progress_callback Input parameter. Return value. Calls: std::chrono::steady_clock::now(), empty(), addError(), ingestStreaming(), ingestBatch(), count(), std::string(), what().

#### `IngestionStats ingestBatch(const std::string &api_url, const std::string &, ProgressCallback callback)`
- Source: `src/ingestion/huggingface_connector.cpp`:629
- Brief: Helper: Batch ingestion with retry and OAuth token refresh.
- Parameters:
  - `api_url` (const std::string &): Input parameter.
  - `<unnamed>` (const std::string &): n/a
  - `callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: api_url Input parameter. param Input parameter. callback Input parameter. Return value. Calls: httpGet(), getWithRetry(), buildAuthToken(), isRefreshable(), refreshOAuthToken(), empty(), back(), pop_back().

#### `IngestionStats ingestStreaming(const std::string &api_url, const std::string &, ProgressCallback callback)`
- Source: `src/ingestion/huggingface_connector.cpp`:532
- Brief: Helper: Streaming ingestion with retry and OAuth token refresh.
- Parameters:
  - `api_url` (const std::string &): Input parameter.
  - `<unnamed>` (const std::string &): n/a
  - `callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: api_url Input parameter. param Input parameter. callback Input parameter. Return value. Calls: getDocumentCount(), httpGet(), std::min(), std::to_string(), getWithRetry(), buildAuthToken(), isRefreshable(), refreshOAuthToken().

#### `bool initialize(const SourceConfig &config)`
- Source: `src/ingestion/huggingface_connector.cpp`:301
- Brief: Initialize.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: True when the operation succeeds.
- Details: config Input parameter. True when the operation succeeds. Calls: find(), end(), opt().

#### `bool isAvailable() const`
- Source: `src/ingestion/huggingface_connector.cpp`:342
- Brief: n/a
- Parameters: none

#### `bool refreshOAuthToken(int timeout_ms)`
- Source: `src/ingestion/huggingface_connector.cpp`:496
- Brief: Attempt an OAuth 2.
- Parameters:
  - `timeout_ms` (int): Input parameter.
- Return: True when the operation succeeds.
- Details: timeout_ms Input parameter. True when the operation succeeds. 0 token refresh (RFC 6749 §6). Returns true and updates oauth_config_.access_token on success. Calls: urlEncode(), empty(), httpPost(), hfJsonExtractStringValue(), std::move().

#### `void setApiToken(const std::string &token)`
- Source: `src/ingestion/huggingface_connector.cpp`:683
- Brief: Set Api Token.
- Parameters:
  - `token` (const std::string &): Input parameter.
- Details: token Input parameter. Implements setApiToken without additional internal calls.

#### `void setBatchSize(size_t batch_size)`
- Source: `src/ingestion/huggingface_connector.cpp`:692
- Brief: Set Batch Size.
- Parameters:
  - `batch_size` (size_t): Input parameter.
- Details: batch_size Input parameter. Implements setBatchSize without additional internal calls.

#### `void setDocumentValidator(DocumentValidatorFn v)`
- Source: `src/ingestion/huggingface_connector.cpp`:746
- Brief: Set Document Validator.
- Parameters:
  - `v` (DocumentValidatorFn): Input parameter.
- Details: v Input parameter. Calls: std::move().

#### `void setHttpGetForTesting(ApiHttpGetFn fn)`
- Source: `src/ingestion/huggingface_connector.cpp`:728
- Brief: Set Http Get For Testing.
- Parameters:
  - `fn` (ApiHttpGetFn): Input parameter.
- Details: fn Input parameter. Calls: std::move().

#### `void setHttpPostForTesting(ApiHttpPostFn fn)`
- Source: `src/ingestion/huggingface_connector.cpp`:737
- Brief: Set Http Post For Testing.
- Parameters:
  - `fn` (ApiHttpPostFn): Input parameter.
- Details: fn Input parameter. Calls: std::move().

#### `void setIngestionPolicy(std::shared_ptr< governance::ModelGovernancePolicy > policy)`
- Source: `src/ingestion/huggingface_connector.cpp`:754
- Brief: Set Ingestion Policy.
- Parameters:
  - `policy` (std::shared_ptr< governance::ModelGovernancePolicy >): Input parameter.
- Details: policy Input parameter.

#### `void setOAuthConfig(const OAuthConfig &config)`
- Source: `src/ingestion/huggingface_connector.cpp`:719
- Brief: Set OAuth Config.
- Parameters:
  - `config` (const OAuthConfig &): Input parameter.
- Details: config Input parameter. Implements setOAuthConfig without additional internal calls.

#### `void setRetryConfig(const RetryConfig &config)`
- Source: `src/ingestion/huggingface_connector.cpp`:710
- Brief: Set Retry Config.
- Parameters:
  - `config` (const RetryConfig &): Input parameter.
- Details: config Input parameter. Implements setRetryConfig without additional internal calls.

#### `void setStreamingMode(bool enabled)`
- Source: `src/ingestion/huggingface_connector.cpp`:701
- Brief: Set Streaming Mode.
- Parameters:
  - `enabled` (bool): Input parameter.
- Details: enabled Input parameter. Implements setStreamingMode without additional internal calls.

#### `std::string urlEncode(const std::string &value)`
- Source: `src/ingestion/huggingface_connector.cpp`:476
- Brief: Percent-encode a string for application/x-www-form-urlencoded.
- Parameters:
  - `value` (const std::string &): Input parameter.
- Return: Return value.
- Details: value Input parameter. Return value. Calls: std::isalnum(), std::snprintf().

#### `~Impl()=default`
- Source: `src/ingestion/huggingface_connector.cpp`:293
- Brief: n/a
- Parameters: none

### themis::ingestion::IDocWriter

#### `std::size_t documentCount() const =0`
- Source: `include/ingestion/ingestion_sinks.h`:208
- Brief: Returns the number of documents written.
- Parameters: none

#### `Result< std::string > writeDocument(const BaseEntitySet &entity_set, const std::string &collection="ingested")=0`
- Source: `include/ingestion/ingestion_sinks.h`:202
- Brief: Store the entity set as a document.
- Parameters:
  - `entity_set` (const BaseEntitySet &): Assembled entity set to persist.
  - `collection` (const std::string &): Target collection name in the document store.
- Return: Assigned document ID on success, or an error.
- Details: entity_set Assembled entity set to persist. collection Target collection name in the document store. Assigned document ID on success, or an error.

#### `~IDocWriter()=default`
- Source: `include/ingestion/ingestion_sinks.h`:193
- Brief: n/a
- Parameters: none

### themis::ingestion::IEmbeddingBackend

#### `std::string description() const =0`
- Source: `include/ingestion/inference_backend.h`:256
- Brief: Human-readable backend description for logging.
- Parameters: none
- Details: Example: "multilingual-E5-base ONNX (768-d)"

#### `int dimensions() const =0`
- Source: `include/ingestion/inference_backend.h`:244
- Brief: Number of dimensions in the embedding vector.
- Parameters: none

#### `std::vector< float > embed(const std::string &text)=0`
- Source: `include/ingestion/inference_backend.h`:239
- Brief: Compute a dense embedding for text.
- Parameters:
  - `text` (const std::string &): Input text snippet (UTF-8).
- Return: Dense embedding vector of dimensions() floats. Returns an empty vector on error; callers should check isAvailable() before calling.
- Details: text Input text snippet (UTF-8). Dense embedding vector of dimensions() floats. Returns an empty vector on error; callers should check isAvailable() before calling.

#### `bool isAvailable() const =0`
- Source: `include/ingestion/inference_backend.h`:249
- Brief: Return true when the backend is ready for inference.
- Parameters: none

#### `~IEmbeddingBackend()=default`
- Source: `include/ingestion/inference_backend.h`:229
- Brief: n/a
- Parameters: none

### themis::ingestion::IFormatExtractor

#### `FormatExtractResult extract(std::span< const std::byte > data, const std::string &mime_type, const std::string &filename_hint)=0`
- Source: `include/ingestion/format_extractor.h`:104
- Brief: Extract text and metadata from a raw binary blob.
- Parameters:
  - `data` (std::span< const std::byte >): Raw bytes of the document/media file.
  - `mime_type` (const std::string &): MIME type string, e.g. "application/pdf". The adapter uses this for routing and may override it with a more precise type after magic-byte sniffing.
  - `filename_hint` (const std::string &): Original filename (without path), e.g. "report.pdf". Used for format disambiguation and archive member naming. May be empty.
- Return: FormatExtractResult with extracted text, metadata, and optional child paths.
- Details: data Raw bytes of the document/media file. mime_type MIME type string, e.g. "application/pdf". The adapter uses this for routing and may override it with a more precise type after magic-byte sniffing. filename_hint Original filename (without path), e.g. "report.pdf". Used for format disambiguation and archive member naming. May be empty. FormatExtractResult with extracted text, metadata, and optional child paths.

#### `const char * name() const noexcept=0`
- Source: `include/ingestion/format_extractor.h`:126
- Brief: Human-readable name of this extractor for logging and diagnostics.
- Parameters: none
- Details: Example: "PdfExtractorAdapter", "OfficeExtractorAdapter".

#### `std::vector< std::string > supportedMimeTypes() const =0`
- Source: `include/ingestion/format_extractor.h`:119
- Brief: MIME types this extractor can handle.
- Parameters: none
- Return: Immutable list of supported MIME type strings.
- Details: Used by FormatExtractorFactory to route a file to the right extractor and by IIngestionStep::canHandle() default implementation. An empty vector means "any MIME type" (fall-through / generic extractor). Immutable list of supported MIME type strings.

#### `~IFormatExtractor()=default`
- Source: `include/ingestion/format_extractor.h`:89
- Brief: n/a
- Parameters: none

### themis::ingestion::IFormatExtractorFactory

#### `std::shared_ptr< IFormatExtractor > extractorFor(const std::string &mime_type) const =0`
- Source: `include/ingestion/format_extractor.h`:160
- Brief: Return the extractor registered for mime_type, or nullptr.
- Parameters:
  - `mime_type` (const std::string &): MIME type string, e.g. "application/pdf".
- Return: Shared pointer to the registered extractor, or nullptr when no extractor is registered for that type.
- Details: mime_type MIME type string, e.g. "application/pdf". Shared pointer to the registered extractor, or nullptr when no extractor is registered for that type.

#### `void registerExtractor(std::shared_ptr< IFormatExtractor > extractor)=0`
- Source: `include/ingestion/format_extractor.h`:171
- Brief: Register an extractor for one or more MIME types.
- Parameters:
  - `extractor` (std::shared_ptr< IFormatExtractor >): Extractor instance to register.
- Details: Calling this with an extractor whose supportedMimeTypes() returns {"application/pdf"} registers it for exactly that one MIME type. extractor Extractor instance to register.

#### `std::vector< std::string > registeredMimeTypes() const =0`
- Source: `include/ingestion/format_extractor.h`:177
- Brief: List all MIME types for which an extractor is registered.
- Parameters: none

#### `~IFormatExtractorFactory()=default`
- Source: `include/ingestion/format_extractor.h`:151
- Brief: n/a
- Parameters: none

### themis::ingestion::IGraphWriter

#### `std::size_t edgeCount() const =0`
- Source: `include/ingestion/ingestion_sinks.h`:90
- Brief: Returns the number of edges currently stored.
- Parameters: none

#### `std::size_t nodeCount() const =0`
- Source: `include/ingestion/ingestion_sinks.h`:85
- Brief: Returns the number of nodes currently stored.
- Parameters: none

#### `Result< void > write(const BaseEntitySet &entity_set)`
- Source: `include/ingestion/ingestion_sinks.h`:80
- Brief: Convenience method: write an entire BaseEntitySet.
- Parameters:
  - `entity_set` (const BaseEntitySet &): Input parameter.
- Return: Return value.
- Details: Write. Calls writeEntities() + writeRelations() in order. entity_set Input parameter. Return value. Calls: writeEntities(), writeRelations().

#### `Result< void > writeEntities(const std::vector< BaseEntity > &nodes)=0`
- Source: `include/ingestion/ingestion_sinks.h`:62
- Brief: Upsert a batch of BaseEntity nodes.
- Parameters:
  - `nodes` (const std::vector< BaseEntity > &): Entities to write as graph nodes.
- Return: Error on persistent I/O failure.
- Details: Nodes are keyed by BaseEntity::id; an existing node with the same ID is updated with any new/changed properties. nodes Entities to write as graph nodes. Error on persistent I/O failure.

#### `Result< void > writeRelations(const std::vector< EntityRelation > &edges)=0`
- Source: `include/ingestion/ingestion_sinks.h`:73
- Brief: Upsert a batch of EntityRelation edges.
- Parameters:
  - `edges` (const std::vector< EntityRelation > &): Relations to write as graph edges.
- Return: Error on persistent I/O failure.
- Details: An edge is identified by (from_id, to_id, relation_type); duplicate edges with the same key are merged (properties updated). edges Relations to write as graph edges. Error on persistent I/O failure.

#### `~IGraphWriter()=default`
- Source: `include/ingestion/ingestion_sinks.h`:51
- Brief: n/a
- Parameters: none

### themis::ingestion::IIngestionQualityObserver

#### `void onQualityEvaluated(const std::string &doc_id, const IngestionQualityReport &report) noexcept=0`
- Source: `include/ingestion/ingestion_quality_judge.h`:159
- Brief: Called after every quality evaluation (pass or fail).
- Parameters:
  - `doc_id` (const std::string &): Source URI or generated document identifier.
  - `report` (const IngestionQualityReport &): Full quality report for this pass.
- Details: doc_id Source URI or generated document identifier. report Full quality report for this pass.

#### `void onReIngestionComplete(const std::string &doc_id, int attempt, bool improved) noexcept=0`
- Source: `include/ingestion/ingestion_quality_judge.h`:182
- Brief: Called after a re-ingestion pass finishes.
- Parameters:
  - `doc_id` (const std::string &): Document identifier.
  - `attempt` (int): 1-based attempt counter.
  - `improved` (bool): True when the overall_score improved compared to the previous pass; false when score stayed the same or fell.
- Details: doc_id Document identifier. attempt 1-based attempt counter. improved True when the overall_score improved compared to the previous pass; false when score stayed the same or fell.

#### `void onReIngestionTriggered(const std::string &doc_id, int attempt, const std::vector< std::string > &reasons) noexcept=0`
- Source: `include/ingestion/ingestion_quality_judge.h`:169
- Brief: Called just before a re-ingestion pass is launched.
- Parameters:
  - `doc_id` (const std::string &): Document being re-ingested.
  - `attempt` (int): 1-based attempt counter.
  - `reasons` (const std::vector< std::string > &): Which dimension thresholds were not met.
- Details: doc_id Document being re-ingested. attempt 1-based attempt counter. reasons Which dimension thresholds were not met.

#### `~IIngestionQualityObserver()=default`
- Source: `include/ingestion/ingestion_quality_judge.h`:151
- Brief: n/a
- Parameters: none

### themis::ingestion::IIngestionStep

#### `bool canHandle(const ExtractionContext &ctx) const`
- Source: `include/ingestion/ingestion_step.h`:147
- Brief: Returns true when this step can process the current context.
- Parameters:
  - `ctx` (const ExtractionContext &): n/a
- Details: Default: returns true when supportedMimeTypes() is empty (all MIMEs accepted) or when ctx.manifest.detected_mime matches any entry in supportedMimeTypes(). Override for custom capability checks (e.g. "only run if raw_text is empty", "only run for files < 10 MB").

#### `Result< void > execute(ExtractionContext &ctx, const StepConfig &config)=0`
- Source: `include/ingestion/ingestion_step.h`:126
- Brief: Execute the step, enriching ctx in-place.
- Parameters:
  - `ctx` (ExtractionContext &): Shared pipeline context — modified in-place.
  - `config` (const StepConfig &): Step configuration parsed from the YAML profile.
- Return: Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.
- Details: The step reads any fields it needs from ctx and appends results to the appropriate collections (e.g. ctx.entities, ctx.chunks). It must not clear or overwrite data written by preceding steps. ctx Shared pipeline context — modified in-place. config Step configuration parsed from the YAML profile. Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.

#### `themis::plugins::PluginType getType() const override`
- Source: `include/ingestion/ingestion_step.h`:108
- Brief: Must return PluginType::INGESTION_STEP.
- Parameters: none

#### `std::vector< std::string > supportedMimeTypes() const =0`
- Source: `include/ingestion/ingestion_step.h`:135
- Brief: Returns the MIME types this step can process.
- Parameters: none
- Details: An empty vector means "any MIME type". Used by canHandle() default implementation. Override canHandle() directly for more complex logic.

#### `~IIngestionStep() override=default`
- Source: `include/ingestion/ingestion_step.h`:101
- Brief: n/a
- Parameters: none

### themis::ingestion::IIngestionWorkerNode

#### `IngestionReport ingest(const std::vector< SourceConfig > &sources, const std::string &target_collection, ProgressCallback progress_callback)=0`
- Source: `include/ingestion/ingestion_coordinator.h`:170
- Brief: Ingest the assigned set of sources and return a partial report.
- Parameters:
  - `sources` (const std::vector< SourceConfig > &): Sources assigned to this node
  - `target_collection` (const std::string &): Collection to write ingested documents into
  - `progress_callback` (ProgressCallback): Optional progress callback forwarded to the underlying IngestionManager
- Return: Partial IngestionReport that will be aggregated by the coordinator
- Details: sources Sources assigned to this node target_collection Collection to write ingested documents into progress_callback Optional progress callback forwarded to the underlying IngestionManager Partial IngestionReport that will be aggregated by the coordinator

#### `bool isAvailable() const =0`
- Source: `include/ingestion/ingestion_coordinator.h`:176
- Brief: Returns true when the node is idle and ready to accept work.
- Parameters: none

#### `const std::string & nodeId() const =0`
- Source: `include/ingestion/ingestion_coordinator.h`:159
- Brief: Return this node's unique identifier.
- Parameters: none

#### `~IIngestionWorkerNode()=default`
- Source: `include/ingestion/ingestion_coordinator.h`:156
- Brief: n/a
- Parameters: none

### themis::ingestion::ILeaderElection

#### `LeaderLease getCurrentLease() const =0`
- Source: `include/ingestion/ingestion_coordinator.h`:230
- Brief: Return the current lease snapshot.
- Parameters: none

#### `void revokeLease(const std::string &node_id)=0`
- Source: `include/ingestion/ingestion_coordinator.h`:237
- Brief: Voluntarily release the lease held by node_id.
- Parameters:
  - `node_id` (const std::string &): n/a
- Details: A no-op when node_id does not currently hold the lease.

#### `bool tryAcquireLease(const std::string &node_id, std::chrono::milliseconds ttl)=0`
- Source: `include/ingestion/ingestion_coordinator.h`:226
- Brief: Try to acquire (or renew) the leader lease.
- Parameters:
  - `node_id` (const std::string &): Node requesting leadership
  - `ttl` (std::chrono::milliseconds): Lease duration; must be renewed before expiry
- Return: true if this node is now the leader
- Details: node_id Node requesting leadership ttl Lease duration; must be renewed before expiry true if this node is now the leader

#### `~ILeaderElection()=default`
- Source: `include/ingestion/ingestion_coordinator.h`:217
- Brief: n/a
- Parameters: none

### themis::ingestion::IOAuthTokenManager

#### `std::string getAccessToken()=0`
- Source: `include/ingestion/oauth_token_manager.h`:53
- Brief: Returns the current access token, refreshing if necessary.
- Parameters: none
- Throws:
  - OAuthRefreshExpiredError: when the refresh token has expired (401).
  - std::runtime_error: on persistent refresh failures.
- Details: If the token expires within 60 seconds, a refresh is triggered first. OAuthRefreshExpiredError when the refresh token has expired (401). std::runtime_error on persistent refresh failures.

#### `std::string getBearerAuthorizationHeader()=0`
- Source: `include/ingestion/oauth_token_manager.h`:68
- Brief: Returns the current access token as a Bearer authorization header value.
- Parameters: none
- Details: Format: "Bearer <access_token>"

#### `void refreshToken()=0`
- Source: `include/ingestion/oauth_token_manager.h`:61
- Brief: Force an immediate token refresh.
- Parameters: none
- Throws:
  - OAuthRefreshExpiredError: on 401 from the token endpoint.
  - std::runtime_error: on persistent failures after retries.
- Details: OAuthRefreshExpiredError on 401 from the token endpoint. std::runtime_error on persistent failures after retries.

#### `~IOAuthTokenManager()=default`
- Source: `include/ingestion/oauth_token_manager.h`:43
- Brief: n/a
- Parameters: none

### themis::ingestion::IPersistentVectorWriter

#### `~IPersistentVectorWriter() override=default`
- Source: `include/ingestion/ingestion_sinks.h`:176
- Brief: n/a
- Parameters: none

### themis::ingestion::ISharedCheckpointStore

#### `bool clear(const std::string &source_id)=0`
- Source: `include/ingestion/ingestion_coordinator.h`:71
- Brief: Remove the checkpoint for a source.
- Parameters:
  - `source_id` (const std::string &): n/a
- Return: true if the checkpoint existed and was deleted
- Details: true if the checkpoint existed and was deleted

#### `bool exists(const std::string &source_id) const =0`
- Source: `include/ingestion/ingestion_coordinator.h`:76
- Brief: Check whether a checkpoint exists for a source.
- Parameters:
  - `source_id` (const std::string &): n/a

#### `bool read(const std::string &source_id, IngestionCheckpoint &out) const =0`
- Source: `include/ingestion/ingestion_coordinator.h`:64
- Brief: Read the checkpoint for a source.
- Parameters:
  - `source_id` (const std::string &): Source whose checkpoint to retrieve
  - `out` (IngestionCheckpoint &): Populated on success
- Return: true if a checkpoint was found and read successfully
- Details: source_id Source whose checkpoint to retrieve out Populated on success true if a checkpoint was found and read successfully

#### `bool write(const IngestionCheckpoint &cp)=0`
- Source: `include/ingestion/ingestion_coordinator.h`:56
- Brief: Atomically write (or overwrite) a checkpoint.
- Parameters:
  - `cp` (const IngestionCheckpoint &): n/a
- Return: true on success
- Details: true on success

#### `~ISharedCheckpointStore()=default`
- Source: `include/ingestion/ingestion_coordinator.h`:50
- Brief: n/a
- Parameters: none

### themis::ingestion::ISourceConnector

#### `size_t getDocumentCount() const =0`
- Source: `include/ingestion/ingestion_manager.h`:1407
- Brief: Get total number of documents available.
- Parameters: none
- Return: Document count (0 if unknown)
- Details: Document count (0 if unknown)

#### `IngestionStats ingest(const std::string &target_collection, ProgressCallback progress_callback)=0`
- Source: `include/ingestion/ingestion_manager.h`:1415
- Brief: Ingest documents from source.
- Parameters:
  - `target_collection` (const std::string &): Target collection name
  - `progress_callback` (ProgressCallback): Progress callback
- Return: Ingestion statistics
- Details: target_collection Target collection name progress_callback Progress callback Ingestion statistics

#### `bool initialize(const SourceConfig &config)=0`
- Source: `include/ingestion/ingestion_manager.h`:1395
- Brief: Initialize the connector.
- Parameters:
  - `config` (const SourceConfig &): Source configuration
- Return: true if initialization successful
- Details: config Source configuration true if initialization successful

#### `bool isAvailable() const =0`
- Source: `include/ingestion/ingestion_manager.h`:1401
- Brief: Check if source is available.
- Parameters: none
- Return: true if source can be accessed
- Details: true if source can be accessed

#### `void setDocumentValidator(DocumentValidatorFn validator)`
- Source: `include/ingestion/ingestion_manager.h`:1432
- Brief: Inject a per-document validator that is called before writing.
- Parameters:
  - `validator` (DocumentValidatorFn): Callback to invoke per document; empty fn = disable
- Details: When set, the connector calls validator(content) for each document before counting it as processed. If the result is invalid and the source's SchemaConfig::reject_invalid flag is true, the document is counted as failed instead of processed. The default implementation is a no-op (validators are opt-in per connector). Concrete connectors that support field-level document validation should override this method. validator Callback to invoke per document; empty fn = disable

#### `~ISourceConnector()=default`
- Source: `include/ingestion/ingestion_manager.h`:1388
- Brief: n/a
- Parameters: none

### themis::ingestion::ITensorCoreBridge

#### `Result< void > write(const TensorCoreRecord &record, const std::string &tenant_id)=0`
- Source: `include/ingestion/ingestion_sinks.h`:534
- Brief: Persist one Tensor-Train core record.
- Parameters:
  - `record` (const TensorCoreRecord &): Pre-computed TensorCoreRecord from the decompose step.
  - `tenant_id` (const std::string &): Tenant scope for isolation (validated: non-empty, no '/').
- Return: Error on invalid input or I/O failure.
- Details: record Pre-computed TensorCoreRecord from the decompose step. tenant_id Tenant scope for isolation (validated: non-empty, no '/'). Error on invalid input or I/O failure.

#### `std::size_t writeCount() const =0`
- Source: `include/ingestion/ingestion_sinks.h`:540
- Brief: Number of records successfully written since construction.
- Parameters: none

#### `~ITensorCoreBridge()=default`
- Source: `include/ingestion/ingestion_sinks.h`:525
- Brief: n/a
- Parameters: none

### themis::ingestion::ITensorDecompositionBackend

#### `TensorCoreRecord decompose(const std::vector< float > &embedding, const std::string &chunk_id, const std::string &source_file_id, double epsilon=0.01, std::size_t max_rank=0)=0`
- Source: `include/ingestion/inference_backend.h`:430
- Brief: Decompose a dense embedding vector into TT-format.
- Parameters:
  - `embedding` (const std::vector< float > &): Dense float32 embedding from a prior chunk_embed step.
  - `chunk_id` (const std::string &): Identifier linking result to the originating chunk.
  - `source_file_id` (const std::string &): SHA-256 digest of the originating file.
  - `epsilon` (double): Relative reconstruction error tolerance ε ∈ (0, 1]. Passed directly to TensorTrainDecomposer.
  - `max_rank` (std::size_t): Hard bond-dimension cap (0 = no cap).
- Return: Populated TensorCoreRecord. On error, returns a record with empty serialized_train so callers can degrade gracefully.
- Details: embedding Dense float32 embedding from a prior chunk_embed step. chunk_id Identifier linking result to the originating chunk. source_file_id SHA-256 digest of the originating file. epsilon Relative reconstruction error tolerance ε ∈ (0, 1]. Passed directly to TensorTrainDecomposer. max_rank Hard bond-dimension cap (0 = no cap). Populated TensorCoreRecord. On error, returns a record with empty serialized_train so callers can degrade gracefully.

#### `std::string description() const =0`
- Source: `include/ingestion/inference_backend.h`:461
- Brief: Human-readable description of the backend for logging.
- Parameters: none
- Details: Example: "TensorIngestionBridge → TensorTrainDecomposer (ε=0.01)"

#### `bool isAvailable() const =0`
- Source: `include/ingestion/inference_backend.h`:454
- Brief: Return true when the backend is configured and operational.
- Parameters: none

#### `bool shouldDecompose(const std::vector< float > &embedding, double min_kappa=1.3) const =0`
- Source: `include/ingestion/inference_backend.h`:447
- Brief: κ-gate: estimate whether decomposition is worthwhile.
- Parameters:
  - `embedding` (const std::vector< float > &): The dense vector to probe.
  - `min_kappa` (double): Minimum compression ratio to justify decomposition. Default: 1.3 (boundary from TT boundary analysis).
- Details: Returns true when the pilot compressibility estimate κ ≥ min_kappa. Implementations are permitted to use a randomised approximation. embedding The dense vector to probe. min_kappa Minimum compression ratio to justify decomposition. Default: 1.3 (boundary from TT boundary analysis).

#### `~ITensorDecompositionBackend()=default`
- Source: `include/ingestion/inference_backend.h`:416
- Brief: n/a
- Parameters: none

### themis::ingestion::ITextGenerationBackend

#### `std::string description() const =0`
- Source: `include/ingestion/inference_backend.h`:97
- Brief: Human-readable description of the backend for logging.
- Parameters: none
- Details: Example: "llama.cpp/mistral-7b-Q4_K_M + legal-lora-v2"

#### `std::string generate(const std::string &prompt, int max_tokens=512, double temperature=0.1, const std::string &lora_adapter="")=0`
- Source: `include/ingestion/inference_backend.h`:78
- Brief: Generate text from a prompt.
- Parameters:
  - `prompt` (const std::string &): The full prompt string (already assembled by caller).
  - `max_tokens` (int): Maximum number of tokens to generate.
  - `temperature` (double): Sampling temperature (lower = more deterministic).
  - `lora_adapter` (const std::string &): Optional LoRA adapter identifier / path. Empty string means no adapter.
- Return: Generated text. On unrecoverable error, implementations SHOULD return an empty string rather than throwing, so the ingestion pipeline can degrade gracefully. Exceptions are caught and wrapped by LegalLlmAdapter.
- Details: prompt The full prompt string (already assembled by caller). max_tokens Maximum number of tokens to generate. temperature Sampling temperature (lower = more deterministic). lora_adapter Optional LoRA adapter identifier / path. Empty string means no adapter. Generated text. On unrecoverable error, implementations SHOULD return an empty string rather than throwing, so the ingestion pipeline can degrade gracefully. Exceptions are caught and wrapped by LegalLlmAdapter.

#### `bool isAvailable() const =0`
- Source: `include/ingestion/inference_backend.h`:90
- Brief: Check whether a real backend is available at this moment.
- Parameters: none
- Details: Returns true when the underlying backend is configured and ready for inference (e.g. model loaded, GPU memory available). Returns false during warm-up or when the model has not been configured.

#### `~ITextGenerationBackend()=default`
- Source: `include/ingestion/inference_backend.h`:63
- Brief: n/a
- Parameters: none

### themis::ingestion::ITextGenerationBackendAware

#### `void setTextGenerationBackend(std::shared_ptr< ITextGenerationBackend > backend)=0`
- Source: `include/ingestion/inference_backend.h`:113
- Brief: Replace the backend used by future step executions.
- Parameters:
  - `backend` (std::shared_ptr< ITextGenerationBackend >): n/a

#### `~ITextGenerationBackendAware()=default`
- Source: `include/ingestion/inference_backend.h`:110
- Brief: n/a
- Parameters: none

### themis::ingestion::IVectorWriter

#### `const VectorRecord * findByChunkId(const std::string &chunk_id) const =0`
- Source: `include/ingestion/ingestion_sinks.h`:164
- Brief: Retrieve a vector record accepted by this writer.
- Parameters:
  - `chunk_id` (const std::string &): Exact logical primary key used for the vector record.
- Return: Borrowed record, or nullptr when no record is available.
- Details: chunk_id Exact logical primary key used for the vector record. Borrowed record, or nullptr when no record is available. Persistent writers may return a committed vector after its separate source-row write failed; this lookup does not prove complete source materialization.

#### `std::size_t vectorCount() const =0`
- Source: `include/ingestion/ingestion_sinks.h`:154
- Brief: Returns the number of vectors currently indexed.
- Parameters: none
- Throws:
  - std::runtime_error: if the backing vector cache is inconsistent.
- Details: std::runtime_error if the backing vector cache is inconsistent.

#### `Result< void > writeVectors(const std::vector< VectorRecord > &records, const VectorWriteContext &context)=0`
- Source: `include/ingestion/ingestion_sinks.h`:146
- Brief: Insert or update a batch of VectorRecord entries.
- Parameters:
  - `records` (const std::vector< VectorRecord > &): Vector records to upsert.
  - `context` (const VectorWriteContext &): Authoritative tenant and target collection for this operation; never inferred from record fields.
- Return: Error on capacity overflow or I/O failure.
- Details: Records are keyed by VectorRecord::chunk_id; an existing record is replaced when a new record with the same key is written. Persistent implementations must persist the validated tenant/collection/logical-PK ownership value in the same entity as the vector. records Vector records to upsert. context Authoritative tenant and target collection for this operation; never inferred from record fields. Error on capacity overflow or I/O failure.

#### `~IVectorWriter()=default`
- Source: `include/ingestion/ingestion_sinks.h`:131
- Brief: n/a
- Parameters: none

### themis::ingestion::InMemoryDocWriter

#### `void clear()`
- Source: `include/ingestion/ingestion_sinks.h`:316
- Brief: Clear all stored data.
- Parameters: none
- Details: Clear. Calls: lock().

#### `std::size_t documentCount() const override`
- Source: `include/ingestion/ingestion_sinks.h`:310
- Brief: Returns the number of documents written.
- Parameters: none

#### `std::string getDocument(const std::string &doc_id) const`
- Source: `include/ingestion/ingestion_sinks.h`:313
- Brief: Return stored JSON for a given document ID (empty string if not found).
- Parameters:
  - `doc_id` (const std::string &): n/a

#### `Result< std::string > writeDocument(const BaseEntitySet &entity_set, const std::string &collection) override`
- Source: `include/ingestion/ingestion_sinks.h`:308
- Brief: Write Document.
- Parameters:
  - `entity_set` (const BaseEntitySet &): Input parameter.
  - `collection` (const std::string &): Input parameter.
- Return: Return value.
- Details: entity_set Input parameter. collection Input parameter. Return value. Calls: lock(), std::to_string(), serializeEntitySet().

### themis::ingestion::InMemoryGraphWriter

#### `void clear()`
- Source: `include/ingestion/ingestion_sinks.h`:242
- Brief: Clear all stored data.
- Parameters: none
- Details: Clear. Calls: lock().

#### `std::size_t edgeCount() const override`
- Source: `include/ingestion/ingestion_sinks.h`:235
- Brief: Returns the number of edges currently stored.
- Parameters: none

#### `const std::vector< EntityRelation > & edges() const`
- Source: `include/ingestion/ingestion_sinks.h`:239
- Brief: n/a
- Parameters: none

#### `std::size_t nodeCount() const override`
- Source: `include/ingestion/ingestion_sinks.h`:234
- Brief: Returns the number of nodes currently stored.
- Parameters: none

#### `const std::unordered_map< std::string, BaseEntity > & nodes() const`
- Source: `include/ingestion/ingestion_sinks.h`:238
- Brief: Direct read access for test assertions.
- Parameters: none

#### `Result< void > writeEntities(const std::vector< BaseEntity > &nodes) override`
- Source: `include/ingestion/ingestion_sinks.h`:232
- Brief: Write Entities.
- Parameters:
  - `nodes` (const std::vector< BaseEntity > &): Input parameter.
- Return: Return value.
- Details: nodes Input parameter. Return value. Calls: lock(), find(), end(), emplace(), empty().

#### `Result< void > writeRelations(const std::vector< EntityRelation > &edges) override`
- Source: `include/ingestion/ingestion_sinks.h`:233
- Brief: Write Relations.
- Parameters:
  - `edges` (const std::vector< EntityRelation > &): Input parameter.
- Return: Return value.
- Details: edges Input parameter. Return value. Calls: lock(), std::find_if(), begin(), end(), push_back().

### themis::ingestion::InMemorySharedCheckpointStore

#### `bool clear(const std::string &source_id) override`
- Source: `include/ingestion/ingestion_coordinator.h`:116
- Brief: Clear.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
- Return: True when the operation succeeds.
- Details: source_id Identifier of the source. True when the operation succeeds. Calls: lock(), erase().

#### `bool exists(const std::string &source_id) const override`
- Source: `include/ingestion/ingestion_coordinator.h`:117
- Brief: Check whether a checkpoint exists for a source.
- Parameters:
  - `source_id` (const std::string &): n/a

#### `bool read(const std::string &source_id, IngestionCheckpoint &out) const override`
- Source: `include/ingestion/ingestion_coordinator.h`:114
- Brief: Read the checkpoint for a source.
- Parameters:
  - `source_id` (const std::string &): Source whose checkpoint to retrieve
  - `out` (IngestionCheckpoint &): Populated on success
- Return: true if a checkpoint was found and read successfully
- Details: source_id Source whose checkpoint to retrieve out Populated on success true if a checkpoint was found and read successfully

#### `size_t size() const`
- Source: `include/ingestion/ingestion_coordinator.h`:120
- Brief: n/a
- Parameters: none
- Return: Number of checkpoints currently held in memory.
- Details: Number of checkpoints currently held in memory.

#### `bool write(const IngestionCheckpoint &cp) override`
- Source: `include/ingestion/ingestion_coordinator.h`:113
- Brief: Write.
- Parameters:
  - `cp` (const IngestionCheckpoint &): Input parameter.
- Return: True when the operation succeeds.
- Details: cp Input parameter. True when the operation succeeds. Calls: lock().

### themis::ingestion::InMemoryTensorCoreBridge

#### `void clear()`
- Source: `include/ingestion/ingestion_sinks.h`:576
- Brief: Remove all records (for test cleanup).
- Parameters: none
- Details: Clear. Calls: lk().

#### `const TensorCoreRecord * find(const std::string &tenant_id, const std::string &chunk_id) const`
- Source: `include/ingestion/ingestion_sinks.h`:572
- Brief: Retrieve a record by tenant_id + chunk_id (returns nullptr if absent).
- Parameters:
  - `tenant_id` (const std::string &): n/a
  - `chunk_id` (const std::string &): n/a

#### `std::string makeKey(const std::string &tenant_id, const std::string &chunk_id)`
- Source: `include/ingestion/ingestion_sinks.h`:583
- Brief: Make Key.
- Parameters:
  - `tenant_id` (const std::string &): Identifier of the tenant.
  - `chunk_id` (const std::string &): Identifier of the chunk.
- Return: Return value.
- Details: tenant_id Identifier of the tenant. chunk_id Identifier of the chunk. Return value. Implements makeKey without additional internal calls.

#### `const std::unordered_map< std::string, TensorCoreRecord > & records() const`
- Source: `include/ingestion/ingestion_sinks.h`:569
- Brief: Return all stored records (keyed by <tenant>:<chunk_id>).
- Parameters: none

#### `Result< void > write(const TensorCoreRecord &record, const std::string &tenant_id) override`
- Source: `include/ingestion/ingestion_sinks.h`:563
- Brief: Write.
- Parameters:
  - `record` (const TensorCoreRecord &): Input parameter.
  - `tenant_id` (const std::string &): Identifier of the tenant.
- Return: Return value.
- Details: record Input parameter. tenant_id Identifier of the tenant. Return value. Calls: empty(), ErrVoid(), find(), std::any_of(), begin(), end(), lk(), makeKey().

#### `std::size_t writeCount() const override`
- Source: `include/ingestion/ingestion_sinks.h`:566
- Brief: Number of records successfully written since construction.
- Parameters: none

### themis::ingestion::InMemoryVectorWriter

#### `void clear()`
- Source: `include/ingestion/ingestion_sinks.h`:279
- Brief: Clear all stored data.
- Parameters: none
- Details: Clear. Calls: lock().

#### `const VectorRecord * findByChunkId(const std::string &chunk_id) const override`
- Source: `include/ingestion/ingestion_sinks.h`:271
- Brief: Retrieve a vector record accepted by this writer.
- Parameters:
  - `chunk_id` (const std::string &): Exact logical primary key used for the vector record.
- Return: Borrowed record, or nullptr when no record is available.
- Details: chunk_id Exact logical primary key used for the vector record. Borrowed record, or nullptr when no record is available. Persistent writers may return a committed vector after its separate source-row write failed; this lookup does not prove complete source materialization.

#### `const std::unordered_map< std::string, VectorRecord > & records() const`
- Source: `include/ingestion/ingestion_sinks.h`:274
- Brief: Direct read access for test assertions.
- Parameters: none

#### `std::size_t vectorCount() const override`
- Source: `include/ingestion/ingestion_sinks.h`:270
- Brief: Returns the number of vectors currently indexed.
- Parameters: none
- Throws:
  - std::runtime_error: if the backing vector cache is inconsistent.
- Details: std::runtime_error if the backing vector cache is inconsistent.

#### `Result< void > writeVectors(const std::vector< VectorRecord > &records, const VectorWriteContext &context) override`
- Source: `include/ingestion/ingestion_sinks.h`:268
- Brief: Write Vectors.
- Parameters:
  - `records` (const std::vector< VectorRecord > &): Input parameter.
  - `context` (const VectorWriteContext &): n/a
- Return: Return value.
- Details: records Input parameter. Return value. Calls: lock().

### themis::ingestion::InProcessLeaderElection

#### `LeaderLease getCurrentLease() const override`
- Source: `include/ingestion/ingestion_coordinator.h`:260
- Brief: Return the current lease snapshot.
- Parameters: none

#### `void revokeLease(const std::string &node_id) override`
- Source: `include/ingestion/ingestion_coordinator.h`:262
- Brief: Revoke Lease.
- Parameters:
  - `node_id` (const std::string &): Identifier of the node.
- Details: node_id Identifier of the node. Calls: lock().

#### `bool tryAcquireLease(const std::string &node_id, std::chrono::milliseconds ttl) override`
- Source: `include/ingestion/ingestion_coordinator.h`:257
- Brief: Try Acquire Lease.
- Parameters:
  - `node_id` (const std::string &): Identifier of the node.
  - `ttl` (std::chrono::milliseconds): Input parameter.
- Return: True when the operation succeeds.
- Details: node_id Identifier of the node. ttl Input parameter. True when the operation succeeds. Calls: lock(), std::chrono::steady_clock::now(), isValid().

### themis::ingestion::InProcessWorkerNode

#### `InProcessWorkerNode(const std::string &node_id, const std::string &db_connection)`
- Source: `include/ingestion/ingestion_coordinator.h`:338
- Brief: Construct a worker node.
- Parameters:
  - `node_id` (const std::string &): Unique identifier for this node
  - `db_connection` (const std::string &): Database connection string passed to IngestionManager
- Details: node_id Unique identifier for this node db_connection Database connection string passed to IngestionManager

#### `IngestionReport ingest(const std::vector< SourceConfig > &sources, const std::string &target_collection, ProgressCallback progress_callback) override`
- Source: `include/ingestion/ingestion_coordinator.h`:343
- Brief: Ingest.
- Parameters:
  - `sources` (const std::vector< SourceConfig > &): Input parameter.
  - `target_collection` (const std::string &): Input parameter.
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: sources Input parameter. target_collection Input parameter. progress_callback Input parameter. Return value.

#### `bool isAvailable() const override`
- Source: `include/ingestion/ingestion_coordinator.h`:348
- Brief: Returns true when the node is idle and ready to accept work.
- Parameters: none

#### `const std::string & nodeId() const override`
- Source: `include/ingestion/ingestion_coordinator.h`:341
- Brief: Return this node's unique identifier.
- Parameters: none

### themis::ingestion::IndexSchema

#### `IndexSchema from_json(const nlohmann::json &j)`
- Source: `include/ingestion/reindex_decision_engine.h`:122
- Brief: Load from JSON.
- Parameters:
  - `j` (const nlohmann::json &): JSON object to parse.
- Return: Deserialized IndexSchema.
- Details: j JSON object to parse. Deserialized IndexSchema.

#### `int major_version() const`
- Source: `include/ingestion/reindex_decision_engine.h`:109
- Brief: Extract major version (e.g., "2.0" -> 2).
- Parameters: none
- Return: Major version component
- Details: Major version component

#### `nlohmann::json to_json() const`
- Source: `include/ingestion/reindex_decision_engine.h`:115
- Brief: Convert to JSON.
- Parameters: none
- Return: JSON object with all IndexSchema fields.
- Details: JSON object with all IndexSchema fields.

### themis::ingestion::IngestionAdminApi

#### `IngestionAdminApi(IngestionManager &manager)`
- Source: `include/ingestion/ingestion_manager.h`:1966
- Brief: Construct admin API around an existing IngestionManager.
- Parameters:
  - `manager` (IngestionManager &): Reference to the manager to control (must outlive this object)
- Details: manager Reference to the manager to control (must outlive this object)

#### `IngestionAdminApi(const IngestionAdminApi &)=delete`
- Source: `include/ingestion/ingestion_manager.h`:1970
- Brief: n/a
- Parameters:
  - `<unnamed>` (const IngestionAdminApi &): n/a

#### `bool dismissQuarantineItem(const std::string &item_path)`
- Source: `include/ingestion/ingestion_manager.h`:2052
- Brief: Dismiss (permanently delete) a quarantined item.
- Parameters:
  - `item_path` (const std::string &): Path to the item.
- Return: true if the item was found and removed
- Details: Dismiss Quarantine Item. true if the item was found and removed item_path Path to the item. True when the operation succeeds. Implements dismissQuarantineItem without additional internal calls.

#### `std::string healthJson() const`
- Source: `include/ingestion/ingestion_manager.h`:2067
- Brief: Get a JSON-like health summary string.
- Parameters: none
- Return: JSON string (UTF-8, no trailing newline)
- Details: Returns a compact JSON object with ingestion module health indicators: status: "healthy" \| "degraded" \| "unhealthy" registered_sources: total registered source count enabled_sources: enabled source count quarantine_size: number of quarantined items JSON string (UTF-8, no trailing newline)

#### `std::vector< QuarantineEntry > listQuarantine() const`
- Source: `include/ingestion/ingestion_manager.h`:2017
- Brief: List all items currently in quarantine.
- Parameters: none

#### `std::vector< SourceStatus > listSources() const`
- Source: `include/ingestion/ingestion_manager.h`:1978
- Brief: List all registered sources with availability and document counts.
- Parameters: none

#### `IngestionAdminApi & operator=(const IngestionAdminApi &)=delete`
- Source: `include/ingestion/ingestion_manager.h`:1971
- Brief: n/a
- Parameters:
  - `<unnamed>` (const IngestionAdminApi &): n/a

#### `bool pauseSource(const std::string &source_id)`
- Source: `include/ingestion/ingestion_manager.h`:1990
- Brief: Disable a source so it is skipped in future ingestAll() runs.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
- Return: true if source was found and disabled
- Details: Pause Source. true if source was found and disabled source_id Identifier of the source. True when the operation succeeds. Implements pauseSource without additional internal calls.

#### `bool reconfigureSource(const std::string &source_id, const SourceConfig &new_config)`
- Source: `include/ingestion/ingestion_manager.h`:2009
- Brief: Update the configuration of an already-registered source at runtime.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
  - `new_config` (const SourceConfig &): Input parameter.
- Return: true if the source was found and its configuration replaced
- Details: Reconfigure Source. Delegates to IngestionManager::reconfigureSource(). The change takes effect on the next ingestion run – no restart required. source_id Identifier of the source to update new_config New configuration to apply true if the source was found and its configuration replaced false if no source with source_id is registered source_id Identifier of the source. new_config Input parameter. True when the operation succeeds. Implements reconfigureSource without additional internal calls.

#### `bool resumeSource(const std::string &source_id)`
- Source: `include/ingestion/ingestion_manager.h`:1996
- Brief: Re-enable a previously paused source.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
- Return: true if source was found and re-enabled
- Details: Resume Source. true if source was found and re-enabled source_id Identifier of the source. True when the operation succeeds. Implements resumeSource without additional internal calls.

#### `size_t retryAllQuarantine()`
- Source: `include/ingestion/ingestion_manager.h`:2046
- Brief: Retry all quarantined items that are not permanently failed.
- Parameters: none
- Return: Number of items that were successfully re-ingested
- Details: Retry All Quarantine. Iterates the quarantine list and calls retryQuarantineItem() for every entry whose permanently_failed flag is false. Number of items that were successfully re-ingested Return value. Calls: getQuarantineItems(), retryQuarantineItem().

#### `bool retryQuarantineItem(const std::string &item_path)`
- Source: `include/ingestion/ingestion_manager.h`:2036
- Brief: Retry a single quarantined item with exponential back-off.
- Parameters:
  - `item_path` (const std::string &): Path to the item.
- Return: true if the item was successfully re-ingested and removed from quarantine; false if not found, permanently failed, or all retry attempts were exhausted
- Details: Retry Quarantine Item. When the entry has a raw_payload, the document is written directly without re-running the whole source. On each failed attempt the back-off delay is doubled (capped at RetryConfig::max_delay_ms). If retry_count reaches RetryConfig::max_quarantine_retries the entry is marked permanently_failed and excluded from future retries. If raw_payload is empty (legacy entry) the method falls back to re-running the originating source from the last checkpoint. item_path The quarantined item path/URL true if the item was successfully re-ingested and removed from quarantine; false if not found, permanently failed, or all retry attempts were exhausted item_path Path to the item. True when the operation succeeds. Calls: getQuarantineItems(), std::find_if(), begin(), end(), getRetryConfig(), empty(), std::max(), getDocumentWriteFn().

#### `IngestionStats startSource(const std::string &source_id)`
- Source: `include/ingestion/ingestion_manager.h`:1984
- Brief: Trigger an immediate ingestion run for a single source.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
- Return: Ingestion statistics from the run
- Details: Start Source. Ingestion statistics from the run source_id Identifier of the source. Return value. Calls: ingestSource().

#### `~IngestionAdminApi()=default`
- Source: `include/ingestion/ingestion_manager.h`:1967
- Brief: n/a
- Parameters: none

### themis::ingestion::IngestionBuilder

#### `IngestionBuilder(IngestionBuilder &&) noexcept`
- Source: `include/ingestion/ingestion_manager.h`:1600
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilder &&): n/a

#### `IngestionBuilder(const IngestionBuilder &)=delete`
- Source: `include/ingestion/ingestion_manager.h`:1598
- Brief: n/a
- Parameters:
  - `<unnamed>` (const IngestionBuilder &): n/a

#### `IngestionBuilder(const std::string &db_connection)`
- Source: `include/ingestion/ingestion_manager.h`:1593
- Brief: Construct builder targeting the specified database connection.
- Parameters:
  - `db_connection` (const std::string &): Database connection string or handle
- Details: db_connection Database connection string or handle

#### `std::unique_ptr< IngestionManager > build()`
- Source: `include/ingestion/ingestion_manager.h`:1902
- Brief: Build and return the configured IngestionManager.
- Parameters: none
- Return: Unique pointer to the fully configured manager
- Details: Build. Unique pointer to the fully configured manager Return value. Calls: setRetryConfig(), setRateLimitConfig(), setParallelProcessing(), setTargetCollection(), setDryRun(), registerSource(), setSchemaConfig(), setLegalIngestionConfig().

#### `IngestionBuilder & operator=(IngestionBuilder &&) noexcept`
- Source: `include/ingestion/ingestion_manager.h`:1601
- Brief: n/a
- Parameters:
  - `<unnamed>` (IngestionBuilder &&): n/a

#### `IngestionBuilder & operator=(const IngestionBuilder &)=delete`
- Source: `include/ingestion/ingestion_manager.h`:1599
- Brief: n/a
- Parameters:
  - `<unnamed>` (const IngestionBuilder &): n/a

#### `IngestionBuilder & withApiSource(const std::string &source_id, const std::string &endpoint, std::unordered_map< std::string, std::string > options={}, int priority=5)`
- Source: `include/ingestion/ingestion_manager.h`:1653
- Brief: Register a REST API source (supports cursor and offset/limit pagination).
- Parameters:
  - `source_id` (const std::string &): Unique source identifier
  - `endpoint` (const std::string &): Base URL of the REST API endpoint
  - `options` (std::unordered_map< std::string, std::string >): Optional key/value options (see table above)
  - `priority` (int): Source priority (default 5)
- Return: *this for chaining
- Details: Registers a GenericApiConnector source. Pagination behaviour is controlled through the options map: Key Description Default api_key Bearer token for Authorization: Bearer <token> (none) page_size Items per page 100 pagination_mode "offset" (numeric) or "cursor" (opaque token) "offset" cursor_param Query-parameter name for the cursor / offset "offset" cursor_response_field JSON key in response containing the next cursor "next_cursor" text_field JSON key whose value is the document text "text" max_pages Maximum pages to fetch (0 = unlimited) 0 source_id Unique source identifier endpoint Base URL of the REST API endpoint options Optional key/value options (see table above) priority Source priority (default 5) *this for chaining

#### `IngestionBuilder & withCdcSource(const std::string &source_id, const std::string &connection_url, std::unordered_map< std::string, std::string > options={}, int priority=5)`
- Source: `include/ingestion/ingestion_manager.h`:1797
- Brief: Register a CDC (Change-Data-Capture) source for live database streams.
- Parameters:
  - `source_id` (const std::string &): Unique source identifier
  - `connection_url` (const std::string &): Database connection URL (e.g. postgresql://host:5432/db)
  - `options` (std::unordered_map< std::string, std::string >): Optional key/value options (see table above)
  - `priority` (int): Source priority (default 5)
- Return: *this for chaining
- Details: Registers a CdcConnector source that consumes change events from a live database replication stream (PostgreSQL logical replication, MySQL binlog, or compatible CDC source) and ingests each event as a document. Supported options keys: Key Description Default slot_name Replication slot name (PostgreSQL) or equivalent themis_cdc table_filter Comma-separated table names to capture (empty = all) (all tables) operations Comma-separated ops to capture: INSERT,UPDATE,DELETE INSERT,UPDATE,DELETE text_columns Comma-separated columns to use as document text (full event JSON) batch_size Events per fetch batch 500 max_events Maximum events to consume (0 = unlimited) 0 poll_timeout_ms Poll timeout waiting for new events (milliseconds) 1000 from_lsn Start from this LSN / binlog position (empty = start) (from beginning) source_id Unique source identifier connection_url Database connection URL (e.g. postgresql://host:5432/db) options Optional key/value options (see table above) priority Source priority (default 5) *this for chaining

#### `IngestionBuilder & withConnectorPlugin(const std::string &plugin_name, ConnectorFactory factory)`
- Source: `include/ingestion/ingestion_manager.h`:1835
- Brief: Register a connector factory with the builder.
- Parameters:
  - `plugin_name` (const std::string &): Name of the plugin.
  - `factory` (ConnectorFactory): Input parameter.
- Return: *this for chaining
- Details: With Connector Plugin. The factory is transferred to the IngestionManager produced by build(). Call this method once per plugin before withPluginSource(). plugin_name Non-empty identifier for the plugin factory Zero-argument callable returning a new connector *this for chaining plugin_name Name of the plugin. factory Input parameter. Return value. Calls: std::move().

#### `IngestionBuilder & withDatabaseSource(const std::string &source_id, const std::string &jdbc_url, std::unordered_map< std::string, std::string > options={}, int priority=5)`
- Source: `include/ingestion/ingestion_manager.h`:1738
- Brief: Register a JDBC-compatible database source.
- Parameters:
  - `source_id` (const std::string &): Unique source identifier
  - `jdbc_url` (const std::string &): JDBC connection URL (e.g. jdbc:postgresql://host:5432/db)
  - `options` (std::unordered_map< std::string, std::string >): Optional key/value options (see table above)
  - `priority` (int): Source priority (default 5)
- Return: *this for chaining
- Details: Registers a DatabaseConnector source backed by ODBC. Behaviour is controlled through the options map: Key Description Default query SQL SELECT statement to execute SELECT * FROM <table> table Table name used when query is not set (required if no query) text_columns Comma-separated column names to use as document text (all columns as JSON) batch_size Rows per iteration 500 max_rows Maximum total rows (0 = unlimited) 0 username Database user (never logged) (from DSN) password Database password (never logged) (from DSN) driver ODBC driver name override (inferred from URL) timeout_s Login and query timeout in seconds 30 source_id Unique source identifier jdbc_url JDBC connection URL (e.g. jdbc:postgresql://host:5432/db) options Optional key/value options (see table above) priority Source priority (default 5) *this for chaining

#### `IngestionBuilder & withDryRun(bool enabled=true)`
- Source: `include/ingestion/ingestion_manager.h`:1869
- Brief: Enable dry-run mode (no actual writes).
- Parameters:
  - `enabled` (bool): n/a
- Return: *this for chaining
- Details: *this for chaining

#### `IngestionBuilder & withFilesystemSource(const std::string &source_id, const std::string &path, std::unordered_map< std::string, std::string > options={}, int priority=5)`
- Source: `include/ingestion/ingestion_manager.h`:1625
- Brief: Register a filesystem source.
- Parameters:
  - `source_id` (const std::string &): Unique source identifier
  - `path` (const std::string &): Filesystem path (file or directory)
  - `options` (std::unordered_map< std::string, std::string >): Optional key/value options (recursive, format, …)
  - `priority` (int): Source priority (default 5)
- Return: *this for chaining
- Details: source_id Unique source identifier path Filesystem path (file or directory) options Optional key/value options (recursive, format, …) priority Source priority (default 5) *this for chaining

#### `IngestionBuilder & withHuggingFaceSource(const std::string &source_id, const std::string &dataset, std::unordered_map< std::string, std::string > options={}, int priority=5)`
- Source: `include/ingestion/ingestion_manager.h`:1611
- Brief: Register a HuggingFace dataset source.
- Parameters:
  - `source_id` (const std::string &): Unique source identifier
  - `dataset` (const std::string &): Dataset name (e.g., "lexlms/ger_legal_data")
  - `options` (std::unordered_map< std::string, std::string >): Optional key/value options (split, streaming, token, …)
  - `priority` (int): Source priority (default 5)
- Return: *this for chaining
- Details: source_id Unique source identifier dataset Dataset name (e.g., "lexlms/ger_legal_data") options Optional key/value options (split, streaming, token, …) priority Source priority (default 5) *this for chaining

#### `IngestionBuilder & withKafkaSource(const std::string &source_id, const std::string &brokers, const std::string &topic, std::unordered_map< std::string, std::string > options={}, int priority=5)`
- Source: `include/ingestion/ingestion_manager.h`:1684
- Brief: Register a Kafka consumer source.
- Parameters:
  - `source_id` (const std::string &): Unique source identifier
  - `brokers` (const std::string &): Comma-separated broker list (e.g. "host:9092")
  - `topic` (const std::string &): Kafka topic name to subscribe to
  - `options` (std::unordered_map< std::string, std::string >): Optional key/value options (see table above)
  - `priority` (int): Source priority (default 5)
- Return: *this for chaining
- Details: Registers a KafkaConnector source. Behaviour is controlled through the options map: Key Description Default consumer_group Consumer group ID themis-ingestion message_format "json" (default) or "avro" json text_field JSON key whose value is the document text text schema_registry_url Avro Schema Registry URL (avro format only) (none) poll_timeout_ms Per-poll timeout in milliseconds 1000 max_messages Maximum messages per run (0 = unlimited) 0 session_timeout_ms Consumer session timeout in milliseconds 10000 security_protocol Security protocol plaintext auto_offset_reset Start offset when no committed offset: "earliest", "latest", "none" earliest source_id Unique source identifier brokers Comma-separated broker list (e.g. "host:9092") topic Kafka topic name to subscribe to options Optional key/value options (see table above) priority Source priority (default 5) *this for chaining

#### `IngestionBuilder & withLegalIngestionConfig(const std::string &source_id, const LegalIngestionConfig &config)`
- Source: `include/ingestion/ingestion_manager.h`:1895
- Brief: Register a legal ingestion pipeline configuration for a source.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
  - `config` (const LegalIngestionConfig &): Input parameter.
- Return: *this for chaining
- Details: With Legal Ingestion Config. Equivalent to calling IngestionManager::setLegalIngestionConfig(source_id, config) after build(). source_id Source whose documents the legal pipeline should process config Legal ingestion configuration *this for chaining source_id Identifier of the source. config Input parameter. Return value. Implements withLegalIngestionConfig without additional internal calls.

#### `IngestionBuilder & withObjectStorageSource(const std::string &source_id, const std::string &bucket, std::unordered_map< std::string, std::string > options={}, int priority=5)`
- Source: `include/ingestion/ingestion_manager.h`:1708
- Brief: Register an object-storage source (S3, GCS, or Azure Blob).
- Parameters:
  - `source_id` (const std::string &): Unique source identifier
  - `bucket` (const std::string &): Bucket or container name
  - `options` (std::unordered_map< std::string, std::string >): Optional key/value options
  - `priority` (int): Source priority (default 5)
- Return: *this for chaining
- Details: Supported options keys — see ObjectStorageConnector documentation for the full table. Key options: Key Description Default provider "s3", "gcs", or "azure" s3 prefix Object key prefix filter (none) max_keys Max objects to process (0=all) 0 source_id Unique source identifier bucket Bucket or container name options Optional key/value options priority Source priority (default 5) *this for chaining

#### `IngestionBuilder & withParallelProcessing(bool enabled, size_t max_threads=0)`
- Source: `include/ingestion/ingestion_manager.h`:1856
- Brief: Enable parallel processing.
- Parameters:
  - `enabled` (bool): Input parameter.
  - `max_threads` (size_t): Input parameter.
- Return: *this for chaining
- Details: With Parallel Processing. enabled Whether to use parallel ingestion max_threads Max concurrent sources (0 = hardware_concurrency) *this for chaining enabled Input parameter. max_threads Input parameter. Return value. Implements withParallelProcessing without additional internal calls.

#### `IngestionBuilder & withPluginSource(const std::string &source_id, const std::string &plugin_name, const std::string &location="", std::unordered_map< std::string, std::string > options={}, int priority=5)`
- Source: `include/ingestion/ingestion_manager.h`:1818
- Brief: Register a plugin-backed source connector.
- Parameters:
  - `source_id` (const std::string &): Unique source identifier
  - `plugin_name` (const std::string &): Name of the registered plugin factory
  - `location` (const std::string &): Optional location string passed to the connector via SourceConfig::location
  - `options` (std::unordered_map< std::string, std::string >): Optional key/value options forwarded to the connector
  - `priority` (int): Source priority (default 5)
- Return: *this for chaining
- Details: The source will be driven by a connector instance produced by the factory previously registered under plugin_name (via withConnectorPlugin() or IngestionManager::registerConnectorPlugin()). source_id Unique source identifier plugin_name Name of the registered plugin factory location Optional location string passed to the connector via SourceConfig::location options Optional key/value options forwarded to the connector priority Source priority (default 5) *this for chaining

#### `IngestionBuilder & withRateLimitConfig(const RateLimitConfig &config)`
- Source: `include/ingestion/ingestion_manager.h`:1848
- Brief: Set rate-limit configuration.
- Parameters:
  - `config` (const RateLimitConfig &): Input parameter.
- Return: *this for chaining
- Details: With Rate Limit Config. *this for chaining config Input parameter. Return value. Implements withRateLimitConfig without additional internal calls.

#### `IngestionBuilder & withRetryConfig(const RetryConfig &config)`
- Source: `include/ingestion/ingestion_manager.h`:1842
- Brief: Set retry configuration.
- Parameters:
  - `config` (const RetryConfig &): Input parameter.
- Return: *this for chaining
- Details: With Retry Config. *this for chaining config Input parameter. Return value. Implements withRetryConfig without additional internal calls.

#### `IngestionBuilder & withSchemaValidation(const std::string &source_id, const SchemaConfig &config)`
- Source: `include/ingestion/ingestion_manager.h`:1882
- Brief: Register a per-source schema validation configuration.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
  - `config` (const SchemaConfig &): Input parameter.
- Return: *this for chaining
- Details: With Schema Validation. Equivalent to calling IngestionManager::setSchemaConfig(source_id, config) after build(). Multiple calls with different source_id values are supported; they accumulate independently. source_id Source whose documents the schema should validate config Schema rules to enforce before each write *this for chaining source_id Identifier of the source. config Input parameter. Return value. Implements withSchemaValidation without additional internal calls.

#### `IngestionBuilder & withTargetCollection(const std::string &collection)`
- Source: `include/ingestion/ingestion_manager.h`:1863
- Brief: Set the target collection name.
- Parameters:
  - `collection` (const std::string &): Input parameter.
- Return: *this for chaining
- Details: With Target Collection. *this for chaining collection Input parameter. Return value. Implements withTargetCollection without additional internal calls.

#### `IngestionBuilder & withWebCrawlerSource(const std::string &source_id, const std::string &seed_url, std::unordered_map< std::string, std::string > options={}, int priority=5)`
- Source: `include/ingestion/ingestion_manager.h`:1765
- Brief: Register a web crawler and sitemap source.
- Parameters:
  - `source_id` (const std::string &): Unique source identifier
  - `seed_url` (const std::string &): Starting URL (or sitemap URL when follow_sitemaps=true)
  - `options` (std::unordered_map< std::string, std::string >): Optional key/value options (see table above)
  - `priority` (int): Source priority (default 5)
- Return: *this for chaining
- Details: Registers a WebCrawlerConnector source. Behaviour is controlled through the options map: Key Description Default max_depth Maximum crawl depth (0 = seed URL only) 3 max_pages Maximum pages to crawl (0 = unlimited) 0 user_agent HTTP User-Agent header value ThemisDB-Crawler/1.0 follow_sitemaps Parse XML sitemap at /sitemap.xml automatically true respect_robots Honour robots.txt disallow rules true same_domain_only Follow only URLs on the same domain as the seed true source_id Unique source identifier seed_url Starting URL (or sitemap URL when follow_sitemaps=true) options Optional key/value options (see table above) priority Source priority (default 5) *this for chaining

#### `~IngestionBuilder()`
- Source: `include/ingestion/ingestion_manager.h`:1595
- Brief: n/a
- Parameters: none

### themis::ingestion::IngestionCheckpoint

#### `IngestionCheckpoint()=default`
- Source: `include/ingestion/ingestion_manager.h`:673
- Brief: n/a
- Parameters: none

### themis::ingestion::IngestionCoordinator

#### `IngestionCoordinator(const IngestionCoordinator &)=delete`
- Source: `include/ingestion/ingestion_coordinator.h`:548
- Brief: n/a
- Parameters:
  - `<unnamed>` (const IngestionCoordinator &): n/a

#### `IngestionCoordinator(const IngestionCoordinatorConfig &config=IngestionCoordinatorConfig{})`
- Source: `include/ingestion/ingestion_coordinator.h`:542
- Brief: Construct a coordinator with the given configuration.
- Parameters:
  - `config` (const IngestionCoordinatorConfig &): n/a
- Details: Does not start worker threads; call start() explicitly.

#### `IngestionReport aggregateReports(const std::vector< IngestionReport > &partial) const`
- Source: `include/ingestion/ingestion_coordinator.h`:703
- Brief: n/a
- Parameters:
  - `partial` (const std::vector< IngestionReport > &): n/a

#### `std::string getLeaderNodeId() const`
- Source: `include/ingestion/ingestion_coordinator.h`:592
- Brief: Return the node ID that currently holds the leader lease.
- Parameters: none
- Return: Non-empty string when a valid lease exists; empty otherwise.
- Details: Non-empty string when a valid lease exists; empty otherwise.

#### `CoordinatorMetrics getMetrics() const`
- Source: `include/ingestion/ingestion_coordinator.h`:632
- Brief: n/a
- Parameters: none
- Return: Snapshot of coordinator runtime metrics.
- Details: Snapshot of coordinator runtime metrics.

#### `std::vector< NodeInfo > getNodes() const`
- Source: `include/ingestion/ingestion_coordinator.h`:585
- Brief: Return descriptive information for all registered nodes.
- Parameters: none

#### `std::shared_ptr< ISharedCheckpointStore > getSharedCheckpointStore() const`
- Source: `include/ingestion/ingestion_coordinator.h`:654
- Brief: Return the shared checkpoint store currently in use.
- Parameters: none
- Details: Useful for test assertions (e.g. verifying a checkpoint was written after ingestion).

#### `IngestionReport ingestAll(const std::vector< SourceConfig > &sources, ProgressCallback progress_callback=nullptr)`
- Source: `include/ingestion/ingestion_coordinator.h`:625
- Brief: Run distributed ingestion and return an aggregated report.
- Parameters:
  - `sources` (const std::vector< SourceConfig > &): Input parameter.
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Aggregated IngestionReport
- Details: Ingest All. Steps: Acquire (or renew) the leader lease — returns an empty report if this node cannot become leader within the configured TTL. Partition sources across worker nodes via partitionSources(). Dispatch each partition to the owning node concurrently. Aggregate partial reports and return the combined result. sources Sources to ingest progress_callback Optional callback forwarded to each worker node Aggregated IngestionReport sources Input parameter. progress_callback Input parameter. Return value.

#### `bool isRunning() const`
- Source: `include/ingestion/ingestion_coordinator.h`:568
- Brief: n/a
- Parameters: none
- Return: true after start() and before stop().
- Details: true after start() and before stop().

#### `void leaseRenewalLoop()`
- Source: `include/ingestion/ingestion_coordinator.h`:702
- Brief: Lease Renewal Loop.
- Parameters: none
- Details: Calls: std::chrono::milliseconds(), lk(), load(), wait_for(), getCurrentLease(), isValid(), tryAcquireLease().

#### `IngestionCoordinator & operator=(const IngestionCoordinator &)=delete`
- Source: `include/ingestion/ingestion_coordinator.h`:549
- Brief: n/a
- Parameters:
  - `<unnamed>` (const IngestionCoordinator &): n/a

#### `std::unordered_map< std::string, std::vector< SourceConfig > > partitionSources(const std::vector< SourceConfig > &sources) const`
- Source: `include/ingestion/ingestion_coordinator.h`:607
- Brief: Partition sources across worker nodes using consistent hashing.
- Parameters:
  - `sources` (const std::vector< SourceConfig > &): Sources to distribute
- Return: Map of node_id → sources assigned to that node. If the ring is empty, all sources are grouped under an empty key.
- Details: The source_id of each SourceConfig is hashed onto the ring. Sources that hash to the same node are grouped together. sources Sources to distribute Map of node_id → sources assigned to that node. If the ring is empty, all sources are grouped under an empty key.

#### `void registerNode(std::shared_ptr< IIngestionWorkerNode > node)`
- Source: `include/ingestion/ingestion_coordinator.h`:580
- Brief: Register an external or mock worker node.
- Parameters:
  - `node` (std::shared_ptr< IIngestionWorkerNode >): Input parameter.
- Details: Register Node. The node is added to the consistent hash ring and will receive source assignments on the next ingestAll() call. node Worker node implementing IIngestionWorkerNode node Input parameter. Calls: lock(), nodeId(), push_back(), addNode().

#### `void setLeaderElectionForTesting(std::shared_ptr< ILeaderElection > election)`
- Source: `include/ingestion/ingestion_coordinator.h`:663
- Brief: Inject a custom leader election backend (testing / simulation only).
- Parameters:
  - `election` (std::shared_ptr< ILeaderElection >): Input parameter.
- Details: Set Leader Election For Testing. Must be called before start(). election Input parameter.

#### `void setSharedCheckpointStore(std::shared_ptr< ISharedCheckpointStore > store)`
- Source: `include/ingestion/ingestion_coordinator.h`:646
- Brief: Replace the shared checkpoint store.
- Parameters:
  - `store` (std::shared_ptr< ISharedCheckpointStore >): Input parameter.
- Throws:
  - std::logic_error: if called while the coordinator is running.
- Details: Set Shared Checkpoint Store. Must be called before start(). The default store is an InMemorySharedCheckpointStore, which is sufficient for single-process deployments. Multi-host deployments should provide a Redis- or database-backed implementation before starting the coordinator. std::logic_error if called while the coordinator is running. store Input parameter.

#### `void setSharedCheckpointStoreForTesting(std::shared_ptr< ISharedCheckpointStore > store)`
- Source: `include/ingestion/ingestion_coordinator.h`:673
- Brief: Alias for setSharedCheckpointStore() — test code only.
- Parameters:
  - `store` (std::shared_ptr< ISharedCheckpointStore >): Input parameter.
- Throws:
  - std::logic_error: if called while the coordinator is running.
- Details: Set Shared Checkpoint Store For Testing. Prefer setSharedCheckpointStore() in production. This alias is kept so that existing test code continues to compile. std::logic_error if called while the coordinator is running. store Input parameter.

#### `void start()`
- Source: `include/ingestion/ingestion_coordinator.h`:558
- Brief: Start the coordinator and all worker nodes.
- Parameters: none
- Details: Start. Idempotent: safe to call on an already-running coordinator. Calls: exchange(), lock(), empty(), std::to_string(), push_back(), addNode(), store(), std::thread().

#### `void stop()`
- Source: `include/ingestion/ingestion_coordinator.h`:565
- Brief: Gracefully stop the coordinator and wait for in-flight work.
- Parameters: none
- Details: Stop. Revokes the leader lease so that another node may take over immediately. Calls: exchange(), lk(), store(), notify_all(), joinable(), join(), revokeLease().

#### `~IngestionCoordinator()`
- Source: `include/ingestion/ingestion_coordinator.h`:545
- Brief: n/a
- Parameters: none

### themis::ingestion::IngestionCoordinatorConfig

#### `IngestionCoordinatorConfig()=default`
- Source: `include/ingestion/ingestion_coordinator.h`:474
- Brief: n/a
- Parameters: none

### themis::ingestion::IngestionError

#### `IngestionError()=default`
- Source: `include/ingestion/ingestion_manager.h`:137
- Brief: n/a
- Parameters: none

#### `IngestionError(IngestionErrorCode c, IngestionErrorSeverity sev, const std::string &msg, const std::string &sid="", const std::string &det="")`
- Source: `include/ingestion/ingestion_manager.h`:139
- Brief: n/a
- Parameters:
  - `c` (IngestionErrorCode): n/a
  - `sev` (IngestionErrorSeverity): n/a
  - `msg` (const std::string &): n/a
  - `sid` (const std::string &): n/a
  - `det` (const std::string &): n/a

#### `bool isFatal() const`
- Source: `include/ingestion/ingestion_manager.h`:145
- Brief: n/a
- Parameters: none

#### `bool isOk() const`
- Source: `include/ingestion/ingestion_manager.h`:144
- Brief: n/a
- Parameters: none

#### `bool isRetryable() const`
- Source: `include/ingestion/ingestion_manager.h`:149
- Brief: Returns true for codes that should trigger a retry.
- Parameters: none

#### `bool isWarning() const`
- Source: `include/ingestion/ingestion_manager.h`:146
- Brief: n/a
- Parameters: none

### themis::ingestion::IngestionLineageRecord

#### `IngestionLineageRecord()=default`
- Source: `include/ingestion/ingestion_manager.h`:587
- Brief: n/a
- Parameters: none

### themis::ingestion::IngestionLineageStore

#### `IngestionLineageStore()=default`
- Source: `include/ingestion/ingestion_manager.h`:602
- Brief: n/a
- Parameters: none

#### `void clear()`
- Source: `include/ingestion/ingestion_manager.h`:643
- Brief: Remove all records (thread-safe).
- Parameters: none

#### `std::vector< IngestionLineageRecord > getAll() const`
- Source: `include/ingestion/ingestion_manager.h`:637
- Brief: Return a copy of all stored records (thread-safe).
- Parameters: none

#### `std::vector< IngestionLineageRecord > getByCorrelationId(const std::string &run_id) const`
- Source: `include/ingestion/ingestion_manager.h`:624
- Brief: Return all records whose run_correlation_id matches (thread-safe).
- Parameters:
  - `run_id` (const std::string &): n/a

#### `std::vector< IngestionLineageRecord > getBySource(const std::string &source_id) const`
- Source: `include/ingestion/ingestion_manager.h`:611
- Brief: Return all records whose source_id matches (thread-safe).
- Parameters:
  - `source_id` (const std::string &): n/a

#### `void record(IngestionLineageRecord r)`
- Source: `include/ingestion/ingestion_manager.h`:605
- Brief: Append a lineage record (thread-safe).
- Parameters:
  - `r` (IngestionLineageRecord): n/a

#### `size_t size() const`
- Source: `include/ingestion/ingestion_manager.h`:649
- Brief: Number of records currently stored (thread-safe).
- Parameters: none

### themis::ingestion::IngestionManager

#### `IngestionManager(const IngestionManager &)=delete`
- Source: `include/ingestion/ingestion_manager.h`:819
- Brief: n/a
- Parameters:
  - `<unnamed>` (const IngestionManager &): n/a

#### `IngestionManager(const std::string &db_connection)`
- Source: `include/ingestion/ingestion_manager.h`:814
- Brief: Construct ingestion manager.
- Parameters:
  - `db_connection` (const std::string &): Database connection string or handle
- Details: db_connection Database connection string or handle

#### `void addToQuarantine(QuarantineEntry entry)`
- Source: `include/ingestion/ingestion_manager.h`:1006
- Brief: Directly inject an entry into the quarantine list.
- Parameters:
  - `entry` (QuarantineEntry): Input parameter.
- Details: Add To Quarantine. Allows callers (e.g. external importers, unit tests) to queue a document for retry without going through a full ingestion run. entry The entry to add entry Input parameter. Calls: std::move().

#### `bool clearCheckpoint(const std::string &source_id)`
- Source: `include/ingestion/ingestion_manager.h`:1125
- Brief: Delete the stored checkpoint for a source.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
- Return: true if a checkpoint existed and was removed
- Details: Clear Checkpoint. Call this to force a full re-ingest on the next run. true if a checkpoint existed and was removed source_id Identifier of the source. True when the operation succeeds. Implements clearCheckpoint without additional internal calls.

#### `void clearLineageRecords()`
- Source: `include/ingestion/ingestion_manager.h`:1233
- Brief: Remove all stored lineage records.
- Parameters: none
- Details: Clear Lineage Records. Implements clearLineageRecords without additional internal calls.

#### `void clearQuarantine()`
- Source: `include/ingestion/ingestion_manager.h`:984
- Brief: Clear the entire quarantine list.
- Parameters: none
- Details: Clear Quarantine. Implements clearQuarantine without additional internal calls.

#### `Result< void > configureFilesystemWorkflowPublication(std::shared_ptr< WorkflowEngine > engine, IngestionSinkBundle sinks, VectorWriteContext context)`
- Source: `include/ingestion/ingestion_manager.h`:910
- Brief: Configure acknowledged filesystem workflow publication.
- Parameters:
  - `engine` (std::shared_ptr< WorkflowEngine >): Configured workflow engine; must not be null.
  - `sinks` (IngestionSinkBundle): Sink bundle containing an IPersistentVectorWriter. Non-persistent writers are rejected. Other sinks are optional and retain the bundle's partial-write semantics.
  - `context` (VectorWriteContext): Ownership supplied by the trusted host; tenant and collection must satisfy the TVOWN schema and collection must match setTargetCollection()/builder configuration.
- Return: Success when the configuration is accepted. Invalid or missing configuration returns an error and leaves filesystem workflow publication fail-closed until a valid configuration is supplied.
- Details: Filesystem sources use the configured workflow to process connector- extracted text and publish the resulting vector records through the supplied sink bundle. A vector sink and valid host-supplied ownership context are mandatory. The context collection must exactly match the manager's current target collection; neither value is inferred from a source or vector record. engine Configured workflow engine; must not be null. sinks Sink bundle containing an IPersistentVectorWriter. Non-persistent writers are rejected. Other sinks are optional and retain the bundle's partial-write semantics. context Ownership supplied by the trusted host; tenant and collection must satisfy the TVOWN schema and collection must match setTargetCollection()/builder configuration. Success when the configuration is accepted. Invalid or missing configuration returns an error and leaves filesystem workflow publication fail-closed until a valid configuration is supplied. A successful item count is reported only after non-empty vector output is accepted by the configured sinks. Sink bundles are not cross-sink transactions; failures can leave partial effects.

#### `bool dismissQuarantineItem(const std::string &item_path)`
- Source: `include/ingestion/ingestion_manager.h`:979
- Brief: Remove a specific item from the quarantine list.
- Parameters:
  - `item_path` (const std::string &): Path to the item.
- Return: true if the item was found and removed
- Details: Dismiss Quarantine Item. item_path Path or URL of the quarantined item true if the item was found and removed item_path Path to the item. True when the operation succeeds. Implements dismissQuarantineItem without additional internal calls.

#### `void enableIncrementalMode(bool enabled)`
- Source: `include/ingestion/ingestion_manager.h`:1102
- Brief: Enable or disable incremental (resume-on-restart) mode.
- Parameters:
  - `enabled` (bool): true to enable incremental mode
- Details: When enabled and a checkpoint directory has been set, ingestion of a source skips documents up to the stored processed_count offset and resumes from there. A new checkpoint is written after each successful source run. enabled true to enable incremental mode

#### `void enableLineageTracking(bool enabled)`
- Source: `include/ingestion/ingestion_manager.h`:1200
- Brief: Enable or disable end-to-end ingestion lineage tracking.
- Parameters:
  - `enabled` (bool): true to enable, false to disable
- Details: When enabled, each call to ingestSource() appends one or more IngestionLineageRecord objects to the internal IngestionLineageStore: Successful batch: one record with status = SUCCESS covering all documents written in that run. Each quarantined item: one record with status = QUARANTINED carrying the item's path as doc_id. Dry-run: one record with status = DRY_RUN; no writes occurred. Lineage tracking is disabled by default to avoid overhead when not needed. enabled true to enable, false to disable

#### `std::vector< IngestionLineageRecord > getAllLineageRecords() const`
- Source: `include/ingestion/ingestion_manager.h`:1228
- Brief: Return all lineage records accumulated since the last clear.
- Parameters: none

#### `bool getCheckpoint(const std::string &source_id, IngestionCheckpoint &out) const`
- Source: `include/ingestion/ingestion_manager.h`:1116
- Brief: Read the current checkpoint for a source (if any).
- Parameters:
  - `source_id` (const std::string &): Source to query
  - `out` (IngestionCheckpoint &): Populated on success
- Return: true if a checkpoint exists and was read
- Details: source_id Source to query out Populated on success true if a checkpoint exists and was read

#### `DocumentWriteFn getDocumentWriteFn() const`
- Source: `include/ingestion/ingestion_manager.h`:1019
- Brief: Return the currently installed document write function (may be empty).
- Parameters: none
- Details: Used internally by IngestionAdminApi::retryQuarantineItem() to obtain the injectable write function without exposing the Impl directly.

#### `bool getLegalIngestionConfig(const std::string &source_id, LegalIngestionConfig &out) const`
- Source: `include/ingestion/ingestion_manager.h`:1258
- Brief: Retrieve the legal ingestion configuration for a source.
- Parameters:
  - `source_id` (const std::string &): Source identifier
  - `out` (LegalIngestionConfig &): Populated with the stored config on success
- Return: true if a legal ingestion config exists for source_id
- Details: source_id Source identifier out Populated with the stored config on success true if a legal ingestion config exists for source_id

#### `std::vector< IngestionLineageRecord > getLineageRecords(const std::string &source_id) const`
- Source: `include/ingestion/ingestion_manager.h`:1213
- Brief: Return all lineage records for a specific source.
- Parameters:
  - `source_id` (const std::string &): Source to query
- Return: Vector of lineage records (may be empty)
- Details: source_id Source to query Vector of lineage records (may be empty)

#### `std::vector< IngestionLineageRecord > getLineageRecordsByRun(const std::string &run_correlation_id) const`
- Source: `include/ingestion/ingestion_manager.h`:1222
- Brief: Return all lineage records associated with an ingestion run.
- Parameters:
  - `run_correlation_id` (const std::string &): Correlation ID from IngestionStats::correlation_id
- Return: Vector of lineage records (may be empty)
- Details: run_correlation_id Correlation ID from IngestionStats::correlation_id Vector of lineage records (may be empty)

#### `std::vector< QuarantineEntry > getQuarantineItems() const`
- Source: `include/ingestion/ingestion_manager.h`:972
- Brief: Get all quarantined items accumulated across ingestion runs.
- Parameters: none
- Return: Vector of quarantine entries
- Details: Vector of quarantine entries

#### `size_t getQuarantineRetrySuccessCount() const`
- Source: `include/ingestion/ingestion_manager.h`:1027
- Brief: Return the cumulative count of successful quarantine retries.
- Parameters: none
- Details: Counts every call to IngestionAdminApi::retryQuarantineItem() that resulted in a successful re-write and removal from quarantine.

#### `std::shared_ptr< ReIngestionController > getReIngestionController() const`
- Source: `include/ingestion/ingestion_manager.h`:1374
- Brief: Return the active ReIngestionController, or nullptr when unset.
- Parameters: none

#### `std::vector< SourceConfig > getRegisteredSources() const`
- Source: `include/ingestion/ingestion_manager.h`:875
- Brief: Get list of registered sources.
- Parameters: none
- Return: Vector of source configurations
- Details: Vector of source configurations

#### `RetryConfig getRetryConfig() const`
- Source: `include/ingestion/ingestion_manager.h`:1011
- Brief: Return the current retry / back-off configuration.
- Parameters: none

#### `bool getSchemaConfig(const std::string &source_id, SchemaConfig &out) const`
- Source: `include/ingestion/ingestion_manager.h`:952
- Brief: Retrieve the schema configuration registered for a source.
- Parameters:
  - `source_id` (const std::string &): Source identifier
  - `out` (SchemaConfig &): Populated with the stored config on success
- Return: true if a schema config exists for source_id
- Details: source_id Source identifier out Populated with the stored config on success true if a schema config exists for source_id

#### `std::shared_ptr< ITextGenerationBackend > getTextGenerationBackend() const`
- Source: `include/ingestion/ingestion_manager.h`:1322
- Brief: Return the currently configured text-generation backend.
- Parameters: none
- Details: Never returns null: if no backend has been set the result is a NullTextGenerationBackend.

#### `std::shared_ptr<::themis::ingestion::WorkflowEngine > getWorkflowEngine() const`
- Source: `include/ingestion/ingestion_manager.h`:1349
- Brief: Return the currently configured workflow engine, or nullptr.
- Parameters: none

#### `void incrementQuarantineRetrySuccess()`
- Source: `include/ingestion/ingestion_manager.h`:1037
- Brief: Increment the quarantine retry success counter by one.
- Parameters: none
- Details: Increment Quarantine Retry Success. Called by IngestionAdminApi::retryQuarantineItem() on each successful per-document retry. Exposed as a public method so that external callers (e.g. admin REST handlers) can maintain accurate metrics when invoking the retry logic directly. Implements incrementQuarantineRetrySuccess without additional internal calls.

#### `IngestionReport ingestAll(ProgressCallback progress_callback=nullptr)`
- Source: `include/ingestion/ingestion_manager.h`:869
- Brief: Ingest data from all registered sources.
- Parameters:
  - `progress_callback` (ProgressCallback): Optional progress callback
- Return: Overall ingestion report
- Details: progress_callback Optional progress callback Overall ingestion report

#### `IngestionStats ingestSource(const std::string &source_id, ProgressCallback progress_callback=nullptr)`
- Source: `include/ingestion/ingestion_manager.h`:861
- Brief: Ingest data from a specific source.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Ingestion statistics
- Details: Ingest Source. source_id Source identifier progress_callback Optional progress callback Ingestion statistics source_id Identifier of the source. progress_callback Input parameter. Return value. Implements ingestSource without additional internal calls.

#### `bool isDryRun() const`
- Source: `include/ingestion/ingestion_manager.h`:966
- Brief: Check whether dry-run mode is active.
- Parameters: none

#### `bool isIncrementalMode() const`
- Source: `include/ingestion/ingestion_manager.h`:1107
- Brief: Check whether incremental mode is active.
- Parameters: none

#### `bool isLineageTrackingEnabled() const`
- Source: `include/ingestion/ingestion_manager.h`:1205
- Brief: Return whether lineage tracking is currently active.
- Parameters: none

#### `std::vector< std::string > listConnectorPlugins() const`
- Source: `include/ingestion/ingestion_manager.h`:1179
- Brief: List the names of all registered plugin connectors.
- Parameters: none
- Return: Sorted vector of plugin names
- Details: Sorted vector of plugin names

#### `IngestionManager & operator=(const IngestionManager &)=delete`
- Source: `include/ingestion/ingestion_manager.h`:820
- Brief: n/a
- Parameters:
  - `<unnamed>` (const IngestionManager &): n/a

#### `bool pauseSource(const std::string &source_id)`
- Source: `include/ingestion/ingestion_manager.h`:1070
- Brief: Disable a registered source.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
- Return: true if source was found and disabled
- Details: Pause Source. Disabled sources are skipped in future ingestAll() calls. source_id Source to disable true if source was found and disabled source_id Identifier of the source. True when the operation succeeds. Implements pauseSource without additional internal calls.

#### `SourcePreview previewSource(const std::string &source_id, size_t max_documents=5) const`
- Source: `include/ingestion/ingestion_manager.h`:1060
- Brief: Preview a source – fetch the first N documents without writing.
- Parameters:
  - `source_id` (const std::string &): Source to preview
  - `max_documents` (size_t): Maximum number of document contents to return (capped at 100 to avoid memory exhaustion)
- Return: SourcePreview containing sample documents and total count
- Details: Useful for validating source configuration, inspecting content quality, or estimating ingestion size before committing to a full run. source_id Source to preview max_documents Maximum number of document contents to return (capped at 100 to avoid memory exhaustion) SourcePreview containing sample documents and total count

#### `bool reconfigureSource(const std::string &source_id, const SourceConfig &new_config)`
- Source: `include/ingestion/ingestion_manager.h`:852
- Brief: Update the configuration of an already-registered source at runtime.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
  - `new_config` (const SourceConfig &): Input parameter.
- Return: true if the source was found and its configuration replaced
- Details: Reconfigure Source. Atomically replaces the stored SourceConfig for source_id with new_config. The change takes effect on the next call to ingestSource() or ingestAll() – no restart required. The new_config.source_id field is ignored; the source is always identified by the source_id parameter so callers cannot accidentally reassign an entry to a different key. source_id Identifier of the source to update new_config New configuration to apply true if the source was found and its configuration replaced false if no source with source_id is registered source_id Identifier of the source. new_config Input parameter. True when the operation succeeds. Implements reconfigureSource without additional internal calls.

#### `void registerConnectorPlugin(const std::string &plugin_name, ConnectorFactory factory)`
- Source: `include/ingestion/ingestion_manager.h`:1163
- Brief: Register a third-party connector factory under a plugin name.
- Parameters:
  - `plugin_name` (const std::string &): Name of the plugin.
  - `factory` (ConnectorFactory): Input parameter.
- Details: Register Connector Plugin. The factory is stored in this manager's plugin registry. Once registered, a source with type == SourceType::PLUGIN and options["plugin_name"] == plugin_name will be backed by a connector created by invoking factory(). Re-registering an existing name overwrites the previous factory. plugin_name Unique name identifying the plugin (e.g. "my_plugin") factory Zero-argument callable returning a new connector plugin_name Name of the plugin. factory Input parameter. Calls: std::move().

#### `bool registerSource(const SourceConfig &config)`
- Source: `include/ingestion/ingestion_manager.h`:827
- Brief: Register a data source for ingestion.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: true if registration successful
- Details: Register Source. config Source configuration true if registration successful config Input parameter. True when the operation succeeds. Implements registerSource without additional internal calls.

#### `bool resumeSource(const std::string &source_id)`
- Source: `include/ingestion/ingestion_manager.h`:1077
- Brief: Re-enable a previously disabled source.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
- Return: true if source was found and re-enabled
- Details: Resume Source. source_id Source to re-enable true if source was found and re-enabled source_id Identifier of the source. True when the operation succeeds. Implements resumeSource without additional internal calls.

#### `LegalExtractionResult runLegalExtraction(const std::string &document_id, const std::string &text, const LegalIngestionConfig &config) const`
- Source: `include/ingestion/ingestion_manager.h`:1277
- Brief: Run the legal extraction pipeline on a single document text.
- Parameters:
  - `document_id` (const std::string &): Identifier for the document (used in result)
  - `text` (const std::string &): Raw legal document text
  - `config` (const LegalIngestionConfig &): Pipeline configuration to apply
- Return: LegalExtractionResult with provisions and quality scores
- Details: Applies deontic extraction, semantic validation, and (when LegalIngestionConfig::validate_references is true) reference validation to the supplied text. The result is independent of any registered source. Useful for ad-hoc extraction or testing the pipeline without triggering a full ingestion run. document_id Identifier for the document (used in result) text Raw legal document text config Pipeline configuration to apply LegalExtractionResult with provisions and quality scores

#### `void setApiHttpGetForTesting(ApiHttpGetFn fn)`
- Source: `include/ingestion/ingestion_manager.h`:1135
- Brief: Inject a mock HTTP GET function for all HTTP-based connectors (testing only).
- Parameters:
  - `fn` (ApiHttpGetFn): Input parameter.
- Details: Set Api Http Get For Testing. When set, every GenericApiConnector and HuggingFaceConnector created by this manager will have the supplied function installed via setHttpGetForTesting() before its first use. Pass an empty ApiHttpGetFn{} to restore real HTTP. fn Input parameter. Calls: std::move().

#### `void setCheckpointDir(const std::string &checkpoint_dir)`
- Source: `include/ingestion/ingestion_manager.h`:1090
- Brief: Configure the directory used for persistent checkpoints.
- Parameters:
  - `checkpoint_dir` (const std::string &): Input parameter.
- Details: Set Checkpoint Dir. When set, ingestSource() and ingestAll() automatically read/write checkpoint files so that runs can be resumed after interruption. The directory must already exist. checkpoint_dir Absolute path to an existing directory checkpoint_dir Input parameter. Implements setCheckpointDir without additional internal calls.

#### `void setDocumentWriteForTesting(DocumentWriteFn fn)`
- Source: `include/ingestion/ingestion_manager.h`:1146
- Brief: Inject a mock document write function for quarantine retry tests (testing only).
- Parameters:
  - `fn` (DocumentWriteFn): Input parameter.
- Details: Set Document Write For Testing. When set, IngestionAdminApi::retryQuarantineItem() calls this function instead of assuming that every write succeeds. This allows tests to exercise both the success and failure code paths of the quarantine retry loop. Pass an empty DocumentWriteFn{} to restore the default behaviour (always succeed). fn Input parameter. Calls: std::move().

#### `void setDryRun(bool enabled)`
- Source: `include/ingestion/ingestion_manager.h`:961
- Brief: Enable dry-run mode (scan only, no actual insertion).
- Parameters:
  - `enabled` (bool): true to enable dry-run mode
- Details: In dry-run mode ingestAll() / ingestSource() scan sources and count documents but do not write anything to the target collection. enabled true to enable dry-run mode

#### `void setLegalIngestionConfig(const std::string &source_id, const LegalIngestionConfig &config)`
- Source: `include/ingestion/ingestion_manager.h`:1248
- Brief: Register a legal ingestion configuration for a source.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
  - `config` (const LegalIngestionConfig &): Input parameter.
- Details: Set Legal Ingestion Config. When enabled, documents ingested from source_id are run through the semantic extraction pipeline (deontic extraction + semantic validation + optional reference validation). The pipeline results are recorded in the ingestion lineage as transformation steps. source_id Source to configure config Legal ingestion configuration source_id Identifier of the source. config Input parameter. Implements setLegalIngestionConfig without additional internal calls.

#### `void setParallelProcessing(bool enabled, size_t max_threads=0)`
- Source: `include/ingestion/ingestion_manager.h`:920
- Brief: Enable/disable parallel ingestion.
- Parameters:
  - `enabled` (bool): Input parameter.
  - `max_threads` (size_t): Input parameter.
- Details: Set Parallel Processing. enabled Whether to enable parallel processing max_threads Maximum number of threads (0 = auto) enabled Input parameter. max_threads Input parameter. Implements setParallelProcessing without additional internal calls.

#### `void setRateLimitConfig(const RateLimitConfig &config)`
- Source: `include/ingestion/ingestion_manager.h`:1047
- Brief: Configure per-source rate limiting.
- Parameters:
  - `config` (const RateLimitConfig &): Input parameter.
- Details: Set Rate Limit Config. config Rate-limit settings (requests/sec, bytes/hour) When enabled, connectors are throttled to the configured rate. Excess requests are delayed (blocking back-pressure). Byte-hour quota violations emit a QUOTA_EXCEEDED error. config Input parameter. Implements setRateLimitConfig without additional internal calls.

#### `void setReIngestionController(std::shared_ptr< ReIngestionController > controller)`
- Source: `include/ingestion/ingestion_manager.h`:1369
- Brief: Attach a ReIngestionController for runtime quality control.
- Parameters:
  - `controller` (std::shared_ptr< ReIngestionController >): Input parameter.
- Details: - LLM-as-judge re-ingestion quality control (v2. When set, every call to ingestFile() (or the equivalent workflow- engine path) is wrapped in the quality-judge feedback loop: Run WorkflowEngine on the document. Evaluate extraction quality via the injected IngestionQualityJudge. If quality fails and attempts remain, re-run with targeted hints. Persist the best-quality extraction context. Pass nullptr to disable the quality-control loop and fall back to a single-pass ingestion (legacy behaviour). controller Configured ReIngestionController instance, or nullptr. controller Input parameter. 1) ----------------- Calls: lock(), std::move().

#### `void setRetryConfig(const RetryConfig &config)`
- Source: `include/ingestion/ingestion_manager.h`:926
- Brief: Configure retry behaviour for connectors.
- Parameters:
  - `config` (const RetryConfig &): Input parameter.
- Details: Set Retry Config. config Retry and timeout settings config Input parameter. Implements setRetryConfig without additional internal calls.

#### `void setSchemaConfig(const std::string &source_id, const SchemaConfig &config)`
- Source: `include/ingestion/ingestion_manager.h`:943
- Brief: Register a per-source schema that is applied before each write.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
  - `config` (const SchemaConfig &): Input parameter.
- Details: Set Schema Config. When a schema is set for source_id, every document produced by that source is validated via DocumentValidatorFn before being written to the target collection. Documents that fail validation are counted as failures; when SchemaConfig::reject_invalid is true (the default) they are also added to the quarantine queue. Call with a default-constructed SchemaConfig (or SchemaConfig{} with isEnabled() == false) to remove validation for a source. source_id Source whose documents the schema applies to config Schema rules to enforce source_id Identifier of the source. config Input parameter. Implements setSchemaConfig without additional internal calls.

#### `void setTargetCollection(const std::string &collection_name)`
- Source: `include/ingestion/ingestion_manager.h`:884
- Brief: Set target collection for ingested documents.
- Parameters:
  - `collection_name` (const std::string &): Name of the collection.
- Details: Set Target Collection. collection_name Name of target collection A configured filesystem vector publication captures an explicit VectorWriteContext; changing this target to a different collection makes subsequent filesystem publication fail closed. collection_name Name of the collection. Implements setTargetCollection without additional internal calls.

#### `void setTextGenerationBackend(std::shared_ptr< ITextGenerationBackend > backend)`
- Source: `include/ingestion/ingestion_manager.h`:1313
- Brief: Inject a text-generation backend into the ingestion pipeline.
- Parameters:
  - `backend` (std::shared_ptr< ITextGenerationBackend >): Input parameter.
- Details: Set Text Generation Backend. When set, runLegalExtraction() builds a LegalLlmAdapter backed by this backend and injects it into the SemanticValidator so deontic extraction uses LLM inference instead of regex. The ingestion module never sees a concrete LLM class — it only depends on ITextGenerationBackend (defined in ingestion/inference_backend.h). The LlmIngestionBridge (in llm/) is the only binding between the two modules and is provided by wiring code (main / server bootstrap). Passing nullptr (or not calling this method) resets to the default NullTextGenerationBackend, which falls back to regex extraction. Thread-safety: the backend pointer is stored once at startup; concurrent calls to runLegalExtraction() are safe as long as the backend itself is thread-safe (required by ITextGenerationBackend contract). Example (wiring code): #include"llm/llm_ingestion_bridge.h" autobridge=std::make_shared<LlmIngestionBridge>(); mgr.setTextGenerationBackend(bridge); backend Shared pointer to any ITextGenerationBackend. Pass nullptr to fall back to NullTextGenerationBackend. backend Input parameter. Calls: lock(), std::move().

#### `void setWorkflowEngine(std::shared_ptr<::themis::ingestion::WorkflowEngine > engine)`
- Source: `include/ingestion/ingestion_manager.h`:1344
- Brief: Inject the workflow orchestration engine.
- Parameters:
  - `engine` (std::shared_ptr<::themis::ingestion::WorkflowEngine >): Input parameter.
- Details: Set Workflow Engine. This setting retains workflow routing for source types which explicitly opt into the existing manager workflow path. For a filesystem source it is not a publication configuration: a non-dry-run filesystem run with this engine but without configureFilesystemWorkflowPublication() fails before connector processing rather than reporting count-only success. Configure the workflow, persistent vector sink, explicit owner context, and matching target collection together through that API. Thread-safety: the engine pointer is stored once at startup; concurrent workflow calls are safe as long as the engine itself is thread-safe (guaranteed by WorkflowEngine). engine Shared pointer to a configured WorkflowEngine. Passing nullptr disables this standalone workflow setting; it does not clear a separately configured filesystem publication route. engine Input parameter. Calls: lock(), std::move().

#### `bool unregisterConnectorPlugin(const std::string &plugin_name)`
- Source: `include/ingestion/ingestion_manager.h`:1172
- Brief: Remove a previously registered plugin factory.
- Parameters:
  - `plugin_name` (const std::string &): Name of the plugin.
- Return: true if the plugin existed and was removed
- Details: Unregister Connector Plugin. plugin_name Name of the plugin to remove true if the plugin existed and was removed plugin_name Name of the plugin. True when the operation succeeds. Implements unregisterConnectorPlugin without additional internal calls.

#### `bool unregisterSource(const std::string &source_id)`
- Source: `include/ingestion/ingestion_manager.h`:834
- Brief: Remove a registered source.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
- Return: true if source was found and removed
- Details: Unregister Source. source_id Source identifier true if source was found and removed source_id Identifier of the source. True when the operation succeeds. Implements unregisterSource without additional internal calls.

#### `bool updateQuarantineEntry(const QuarantineEntry &updated)`
- Source: `include/ingestion/ingestion_manager.h`:996
- Brief: Update an existing quarantine entry in-place.
- Parameters:
  - `updated` (const QuarantineEntry &): Input parameter.
- Return: true if a matching entry was found and updated
- Details: Update Quarantine Entry. Finds the entry whose item_path matches updated.item_path and replaces it with the supplied value. Used by the retry mechanism to persist incremented retry counts and permanently_failed flags. updated Entry with the new field values true if a matching entry was found and updated updated Input parameter. True when the operation succeeds. Implements updateQuarantineEntry without additional internal calls.

#### `~IngestionManager()`
- Source: `include/ingestion/ingestion_manager.h`:816
- Brief: n/a
- Parameters: none

### themis::ingestion::IngestionManager::Impl

#### `Impl(const std::string &db_connection)`
- Source: `src/ingestion/ingestion_manager.cpp`:623
- Brief: Impl.
- Parameters:
  - `db_connection` (const std::string &): Input parameter.
- Return: Return value.
- Details: db_connection Input parameter. Return value.

#### `void addToQuarantine(QuarantineEntry entry)`
- Source: `src/ingestion/ingestion_manager.cpp`:1581
- Brief: Add To Quarantine.
- Parameters:
  - `entry` (QuarantineEntry): Input parameter.
- Details: entry Input parameter. Calls: lock(), push_back(), std::move().

#### `bool checkRateLimit(const std::string &source_id, size_t bytes_this_call, IngestionStats &stats)`
- Source: `src/ingestion/ingestion_manager.cpp`:1891
- Brief: Check whether a user exceeds the current rate limit.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
  - `bytes_this_call` (size_t): Input parameter.
  - `stats` (IngestionStats &): Input/output parameter.
- Return: True when the user remains within the configured limit.
- Details: source_id Identifier of the source. bytes_this_call Input parameter. stats Input/output parameter. True when the user remains within the configured limit. Calls: lock(), find(), end(), emplace(), consume(), std::chrono::steady_clock::now(), count(), addError().

#### `bool clearCheckpoint(const std::string &source_id)`
- Source: `src/ingestion/ingestion_manager.cpp`:1764
- Brief: Clear Checkpoint.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
- Return: True when the operation succeeds.
- Details: source_id Identifier of the source. True when the operation succeeds. Calls: lock(), clear().

#### `void clearLineageRecords()`
- Source: `src/ingestion/ingestion_manager.cpp`:1877
- Brief: Clear Lineage Records.
- Parameters: none
- Details: Calls: lock(), clear().

#### `void clearQuarantine()`
- Source: `src/ingestion/ingestion_manager.cpp`:1552
- Brief: Clear Quarantine.
- Parameters: none
- Details: Calls: lock(), clear().

#### `Result< void > configureFilesystemWorkflowPublication(std::shared_ptr< WorkflowEngine > engine, IngestionSinkBundle sinks, VectorWriteContext context)`
- Source: `src/ingestion/ingestion_manager.cpp`:1386
- Brief: n/a
- Parameters:
  - `engine` (std::shared_ptr< WorkflowEngine >): n/a
  - `sinks` (IngestionSinkBundle): n/a
  - `context` (VectorWriteContext): n/a

#### `bool dismissQuarantineItem(const std::string &item_path)`
- Source: `src/ingestion/ingestion_manager.cpp`:1535
- Brief: Dismiss Quarantine Item.
- Parameters:
  - `item_path` (const std::string &): Path to the item.
- Return: True when the operation succeeds.
- Details: item_path Path to the item. True when the operation succeeds. Calls: lock(), std::find_if(), begin(), end(), erase().

#### `void enableIncrementalMode(bool enabled)`
- Source: `src/ingestion/ingestion_manager.cpp`:1734
- Brief: n/a
- Parameters:
  - `enabled` (bool): n/a

#### `std::vector< IngestionLineageRecord > getAllLineageRecords() const`
- Source: `src/ingestion/ingestion_manager.cpp`:1863
- Brief: n/a
- Parameters: none

#### `bool getCheckpoint(const std::string &source_id, IngestionCheckpoint &out) const`
- Source: `src/ingestion/ingestion_manager.cpp`:1740
- Brief: n/a
- Parameters:
  - `source_id` (const std::string &): n/a
  - `out` (IngestionCheckpoint &): n/a

#### `DocumentWriteFn getDocumentWriteFn() const`
- Source: `src/ingestion/ingestion_manager.cpp`:1590
- Brief: n/a
- Parameters: none

#### `bool getLegalIngestionConfig(const std::string &source_id, LegalIngestionConfig &out) const`
- Source: `src/ingestion/ingestion_manager.cpp`:1489
- Brief: n/a
- Parameters:
  - `source_id` (const std::string &): n/a
  - `out` (LegalIngestionConfig &): n/a

#### `std::vector< IngestionLineageRecord > getLineageRecords(const std::string &source_id) const`
- Source: `src/ingestion/ingestion_manager.cpp`:1841
- Brief: n/a
- Parameters:
  - `source_id` (const std::string &): n/a

#### `std::vector< IngestionLineageRecord > getLineageRecordsByRun(const std::string &run_correlation_id) const`
- Source: `src/ingestion/ingestion_manager.cpp`:1852
- Brief: n/a
- Parameters:
  - `run_correlation_id` (const std::string &): n/a

#### `std::vector< QuarantineEntry > getQuarantineItems() const`
- Source: `src/ingestion/ingestion_manager.cpp`:1519
- Brief: n/a
- Parameters: none

#### `size_t getQuarantineRetrySuccessCount() const`
- Source: `src/ingestion/ingestion_manager.cpp`:1600
- Brief: n/a
- Parameters: none

#### `std::vector< SourceConfig > getRegisteredSources() const`
- Source: `src/ingestion/ingestion_manager.cpp`:1361
- Brief: n/a
- Parameters: none

#### `RetryConfig getRetryConfig() const`
- Source: `src/ingestion/ingestion_manager.cpp`:1586
- Brief: n/a
- Parameters: none

#### `bool getSchemaConfig(const std::string &source_id, SchemaConfig &out) const`
- Source: `src/ingestion/ingestion_manager.cpp`:1458
- Brief: n/a
- Parameters:
  - `source_id` (const std::string &): n/a
  - `out` (SchemaConfig &): n/a

#### `void incrementQuarantineRetrySuccess()`
- Source: `src/ingestion/ingestion_manager.cpp`:1608
- Brief: Increment Quarantine Retry Success.
- Parameters: none
- Details: Calls: fetch_add().

#### `IngestionReport ingestAll(ProgressCallback progress_callback)`
- Source: `src/ingestion/ingestion_manager.cpp`:1260
- Brief: n/a
- Parameters:
  - `progress_callback` (ProgressCallback): n/a

#### `IngestionStats ingestFilesystemViaWorkflowEngine(const SourceConfig &config, WorkflowEngine &engine, ProgressCallback progress_callback)`
- Source: `src/ingestion/ingestion_manager.cpp`:1977
- Brief: Ingest Filesystem Via Workflow Engine.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
  - `engine` (WorkflowEngine &): Input/output parameter.
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: config Input parameter. engine Input/output parameter. progress_callback Input parameter. Return value. Calls: source_path(), std::filesystem::exists(), addError(), optionEnabled(), std::filesystem::is_regular_file(), push_back(), std::filesystem::is_directory(), std::filesystem::recursive_directory_iterator().

#### `IngestionStats ingestSource(const std::string &source_id, ProgressCallback progress_callback)`
- Source: `src/ingestion/ingestion_manager.cpp`:687
- Brief: Ingest Source.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: source_id Identifier of the source. progress_callback Input parameter. Return value. Calls: generateCorrelationId(), std::chrono::steady_clock::now(), lock(), find(), end(), addError(), optionLower(), optionEnabled().

#### `bool isDryRun() const`
- Source: `src/ingestion/ingestion_manager.cpp`:1506
- Brief: n/a
- Parameters: none

#### `bool isIncrementalMode() const`
- Source: `src/ingestion/ingestion_manager.cpp`:1738
- Brief: n/a
- Parameters: none

#### `bool isLineageTrackingEnabled() const`
- Source: `src/ingestion/ingestion_manager.cpp`:1831
- Brief: n/a
- Parameters: none

#### `std::vector< std::string > listConnectorPlugins() const`
- Source: `src/ingestion/ingestion_manager.cpp`:1817
- Brief: n/a
- Parameters: none

#### `bool pauseSource(const std::string &source_id)`
- Source: `src/ingestion/ingestion_manager.cpp`:1618
- Brief: Pause Source.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
- Return: True when the operation succeeds.
- Details: source_id Identifier of the source. True when the operation succeeds. Calls: lock(), find(), end().

#### `SourcePreview previewSource(const std::string &source_id, size_t max_documents) const`
- Source: `src/ingestion/ingestion_manager.cpp`:1644
- Brief: n/a
- Parameters:
  - `source_id` (const std::string &): n/a
  - `max_documents` (size_t): n/a

#### `void quarantineFailures(const IngestionStats &stats, const std::string &source_id)`
- Source: `src/ingestion/ingestion_manager.cpp`:1950
- Brief: Quarantine Failures.
- Parameters:
  - `stats` (const IngestionStats &): Input parameter.
  - `source_id` (const std::string &): Identifier of the source.
- Details: stats Input parameter. source_id Identifier of the source. Calls: isFatal(), empty(), lock(), push_back(), std::move().

#### `bool reconfigureSource(const std::string &source_id, const SourceConfig &new_config)`
- Source: `src/ingestion/ingestion_manager.cpp`:666
- Brief: Reconfigure Source.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
  - `new_config` (const SourceConfig &): Input parameter.
- Return: True when the operation succeeds.
- Details: source_id Identifier of the source. new_config Input parameter. True when the operation succeeds. Calls: lock(), find(), end(), std::move().

#### `void registerConnectorPlugin(const std::string &plugin_name, ConnectorFactory factory)`
- Source: `src/ingestion/ingestion_manager.cpp`:1802
- Brief: Register Connector Plugin.
- Parameters:
  - `plugin_name` (const std::string &): Name of the plugin.
  - `factory` (ConnectorFactory): Input parameter.
- Details: plugin_name Name of the plugin. factory Input parameter. Calls: registerFactory(), std::move().

#### `bool registerSource(const SourceConfig &config)`
- Source: `src/ingestion/ingestion_manager.cpp`:639
- Brief: Register Source.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: True when the operation succeeds.
- Details: config Input parameter. True when the operation succeeds. Calls: lock(), find(), end().

#### `bool resumeSource(const std::string &source_id)`
- Source: `src/ingestion/ingestion_manager.cpp`:1634
- Brief: Resume Source.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
- Return: True when the operation succeeds.
- Details: source_id Identifier of the source. True when the operation succeeds. Calls: lock(), find(), end().

#### `void setApiHttpGetForTesting(ApiHttpGetFn fn)`
- Source: `src/ingestion/ingestion_manager.cpp`:1781
- Brief: Set Api Http Get For Testing.
- Parameters:
  - `fn` (ApiHttpGetFn): Input parameter.
- Details: fn Input parameter. Calls: lock(), std::move().

#### `void setCheckpointDir(const std::string &dir)`
- Source: `src/ingestion/ingestion_manager.cpp`:1726
- Brief: ── Checkpoint / incremental ingestion ───────────────────────────────────
- Parameters:
  - `dir` (const std::string &): Input parameter.
- Details: dir Input parameter. Calls: lock(), std::move().

#### `void setDocumentWriteForTesting(DocumentWriteFn fn)`
- Source: `src/ingestion/ingestion_manager.cpp`:1791
- Brief: Set Document Write For Testing.
- Parameters:
  - `fn` (DocumentWriteFn): Input parameter.
- Details: fn Input parameter. Calls: lock(), std::move().

#### `void setDryRun(bool enabled)`
- Source: `src/ingestion/ingestion_manager.cpp`:1505
- Brief: n/a
- Parameters:
  - `enabled` (bool): n/a

#### `void setLegalIngestionConfig(const std::string &source_id, const LegalIngestionConfig &config)`
- Source: `src/ingestion/ingestion_manager.cpp`:1479
- Brief: Set Legal Ingestion Config.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
  - `config` (const LegalIngestionConfig &): Input parameter.
- Details: source_id Identifier of the source. config Input parameter. Calls: lock(), isEnabled(), erase().

#### `void setLineageTrackingEnabled(bool enabled)`
- Source: `src/ingestion/ingestion_manager.cpp`:1821
- Brief: n/a
- Parameters:
  - `enabled` (bool): n/a

#### `void setParallelProcessing(bool enabled, size_t max_threads)`
- Source: `src/ingestion/ingestion_manager.cpp`:1427
- Brief: Set Parallel Processing.
- Parameters:
  - `enabled` (bool): Input parameter.
  - `max_threads` (size_t): Input parameter.
- Details: enabled Input parameter. max_threads Input parameter. Implements setParallelProcessing without additional internal calls.

#### `void setRateLimitConfig(const RateLimitConfig &config)`
- Source: `src/ingestion/ingestion_manager.cpp`:1513
- Brief: Set Rate Limit Config.
- Parameters:
  - `config` (const RateLimitConfig &): Input parameter.
- Details: config Input parameter. Calls: clear().

#### `void setRetryConfig(const RetryConfig &config)`
- Source: `src/ingestion/ingestion_manager.cpp`:1439
- Brief: Set Retry Config.
- Parameters:
  - `config` (const RetryConfig &): Input parameter.
- Details: config Input parameter. Implements setRetryConfig without additional internal calls.

#### `void setSchemaConfig(const std::string &source_id, const SchemaConfig &config)`
- Source: `src/ingestion/ingestion_manager.cpp`:1449
- Brief: Set Schema Config.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
  - `config` (const SchemaConfig &): Input parameter.
- Details: source_id Identifier of the source. config Input parameter. Calls: lock(), isEnabled(), erase().

#### `void setTargetCollection(const std::string &collection_name)`
- Source: `src/ingestion/ingestion_manager.cpp`:1381
- Brief: Set Target Collection.
- Parameters:
  - `collection_name` (const std::string &): Name of the collection.
- Details: collection_name Name of the collection. Implements setTargetCollection without additional internal calls.

#### `bool unregisterConnectorPlugin(const std::string &plugin_name)`
- Source: `src/ingestion/ingestion_manager.cpp`:1813
- Brief: Unregister Connector Plugin.
- Parameters:
  - `plugin_name` (const std::string &): Name of the plugin.
- Return: True when the operation succeeds.
- Details: plugin_name Name of the plugin. True when the operation succeeds. Calls: unregisterFactory().

#### `bool unregisterSource(const std::string &source_id)`
- Source: `src/ingestion/ingestion_manager.cpp`:654
- Brief: Unregister Source.
- Parameters:
  - `source_id` (const std::string &): Identifier of the source.
- Return: True when the operation succeeds.
- Details: source_id Identifier of the source. True when the operation succeeds. Calls: lock(), erase().

#### `bool updateQuarantineEntry(const QuarantineEntry &updated)`
- Source: `src/ingestion/ingestion_manager.cpp`:1563
- Brief: Update Quarantine Entry.
- Parameters:
  - `updated` (const QuarantineEntry &): Input parameter.
- Return: True when the operation succeeds.
- Details: updated Input parameter. True when the operation succeeds. Calls: lock(), std::find_if(), begin(), end().

#### `~Impl()=default`
- Source: `src/ingestion/ingestion_manager.cpp`:631
- Brief: n/a
- Parameters: none

### themis::ingestion::IngestionMetrics

#### `IngestionMetrics()=default`
- Source: `include/ingestion/ingestion_manager.h`:219
- Brief: n/a
- Parameters: none

### themis::ingestion::IngestionMetricsExporter

#### `IngestionMetricsExporter()=default`
- Source: `include/ingestion/ingestion_manager.h`:1528
- Brief: n/a
- Parameters: none

#### `std::string exportText(const IngestionReport &report) const`
- Source: `include/ingestion/ingestion_manager.h`:1540
- Brief: Export an IngestionReport as Prometheus text.
- Parameters:
  - `report` (const IngestionReport &): The report to export
- Return: Prometheus text exposition format string
- Details: report The report to export Prometheus text exposition format string

#### `std::string exportText(const IngestionStats &stats, const std::string &source_id, const std::string &source_type="") const`
- Source: `include/ingestion/ingestion_manager.h`:1554
- Brief: Export a single IngestionStats as Prometheus text.
- Parameters:
  - `stats` (const IngestionStats &): The stats to export
  - `source_id` (const std::string &): Label value for the source_id label
  - `source_type` (const std::string &): Optional label value for the source_type label (e.g., "FILESYSTEM", "HUGGINGFACE")
- Return: Prometheus text exposition format string
- Details: Labels included: source_id, source_type (if provided). Error breakdown by code emitted as errors_by_code_total. stats The stats to export source_id Label value for the source_id label source_type Optional label value for the source_type label (e.g., "FILESYSTEM", "HUGGINGFACE") Prometheus text exposition format string

#### `void setPrefix(const std::string &prefix)`
- Source: `include/ingestion/ingestion_manager.h`:1533
- Brief: Set the metric name prefix (default: "themis_ingestion").
- Parameters:
  - `prefix` (const std::string &): n/a

### themis::ingestion::IngestionQualityJudge

#### `IngestionQualityJudge(std::shared_ptr< ITextGenerationBackend > backend, IngestionJudgeConfig config={})`
- Source: `include/ingestion/ingestion_quality_judge.h`:219
- Brief: Construct with an LLM backend and optional configuration.
- Parameters:
  - `backend` (std::shared_ptr< ITextGenerationBackend >): Text generation backend (must not be null).
  - `config` (IngestionJudgeConfig): Judge configuration; defaults apply when omitted.
- Details: backend Text generation backend (must not be null). config Judge configuration; defaults apply when omitted.

#### `void addObserver(std::shared_ptr< IIngestionQualityObserver > observer)`
- Source: `include/ingestion/ingestion_quality_judge.h`:260
- Brief: Add Observer.
- Parameters:
  - `observer` (std::shared_ptr< IIngestionQualityObserver >): Input parameter.
- Details: observer Input parameter.

#### `std::string buildCompletenessPrompt(const ::themis::ingestion::ExtractionContext &ctx, const std::string &source) const`
- Source: `include/ingestion/ingestion_quality_judge.h`:266
- Brief: n/a
- Parameters:
  - `ctx` (const ::themis::ingestion::ExtractionContext &): n/a
  - `source` (const std::string &): n/a

#### `std::string buildEntityCoveragePrompt(const ::themis::ingestion::ExtractionContext &ctx, const std::string &source) const`
- Source: `include/ingestion/ingestion_quality_judge.h`:270
- Brief: n/a
- Parameters:
  - `ctx` (const ::themis::ingestion::ExtractionContext &): n/a
  - `source` (const std::string &): n/a

#### `std::string buildGroundednessPrompt(const ::themis::ingestion::ExtractionContext &ctx, const std::string &source) const`
- Source: `include/ingestion/ingestion_quality_judge.h`:268
- Brief: n/a
- Parameters:
  - `ctx` (const ::themis::ingestion::ExtractionContext &): n/a
  - `source` (const std::string &): n/a

#### `std::string buildRelationCoherencePrompt(const ::themis::ingestion::ExtractionContext &ctx) const`
- Source: `include/ingestion/ingestion_quality_judge.h`:272
- Brief: n/a
- Parameters:
  - `ctx` (const ::themis::ingestion::ExtractionContext &): n/a

#### `bool checkThresholds(const IngestionQualityReport &r) const noexcept`
- Source: `include/ingestion/ingestion_quality_judge.h`:291
- Brief: n/a
- Parameters:
  - `r` (const IngestionQualityReport &): n/a

#### `double computeOverallScore(const IngestionQualityReport &r) const noexcept`
- Source: `include/ingestion/ingestion_quality_judge.h`:290
- Brief: n/a
- Parameters:
  - `r` (const IngestionQualityReport &): n/a

#### `std::vector< std::string > computeRecommendedSteps(const IngestionQualityReport &r) const`
- Source: `include/ingestion/ingestion_quality_judge.h`:292
- Brief: n/a
- Parameters:
  - `r` (const IngestionQualityReport &): n/a

#### `const IngestionJudgeConfig & config() const noexcept`
- Source: `include/ingestion/ingestion_quality_judge.h`:255
- Brief: n/a
- Parameters: none

#### `IngestionQualityReport evaluate(const ::themis::ingestion::ExtractionContext &ctx) const`
- Source: `include/ingestion/ingestion_quality_judge.h`:238
- Brief: Evaluate the quality of an extraction result.
- Parameters:
  - `ctx` (const ::themis::ingestion::ExtractionContext &): Completed extraction context from the workflow engine.
- Return: Quality report with per-dimension scores and recommendations.
- Details: Uses ctx.raw_text as the reference source for groundedness and completeness checks. If the backend is unavailable or the context is too sparse (< min_text_bytes_for_eval), the report is returned with all scores set to -1.0 and passed = true (fail-open). ctx Completed extraction context from the workflow engine. Quality report with per-dimension scores and recommendations.

#### `IngestionQualityReport evaluate(const ::themis::ingestion::ExtractionContext &ctx, const std::string &source_text) const`
- Source: `include/ingestion/ingestion_quality_judge.h`:250
- Brief: Evaluate with an explicit source text.
- Parameters:
  - `ctx` (const ::themis::ingestion::ExtractionContext &): Extraction context.
  - `source_text` (const std::string &): Reference text for groundedness/completeness checks.
- Return: Quality report.
- Details: Use this when the canonical source text differs from ctx.raw_text (e.g. when comparing against a pre-parsed reference copy). ctx Extraction context. source_text Reference text for groundedness/completeness checks. Quality report.

#### `void notifyEvaluated(const std::string &doc_id, const IngestionQualityReport &report) const noexcept`
- Source: `include/ingestion/ingestion_quality_judge.h`:297
- Brief: n/a
- Parameters:
  - `doc_id` (const std::string &): n/a
  - `report` (const IngestionQualityReport &): n/a

#### `std::vector< std::string > parseBulletList(const std::string &response, const std::string &section_tag) noexcept`
- Source: `include/ingestion/ingestion_quality_judge.h`:284
- Brief: Extract bullet-listed items after "MISSING:" or "UNGROUNDED:" etc.
- Parameters:
  - `response` (const std::string &): n/a
  - `section_tag` (const std::string &): n/a

#### `std::string parseRationale(const std::string &response) noexcept`
- Source: `include/ingestion/ingestion_quality_judge.h`:281
- Brief: Extract a rationale sentence after "RATIONALE:" in response.
- Parameters:
  - `response` (const std::string &): n/a

#### `double parseScore(const std::string &response) noexcept`
- Source: `include/ingestion/ingestion_quality_judge.h`:278
- Brief: n/a
- Parameters:
  - `response` (const std::string &): n/a
- Details: Extract a float score from a line like "SCORE: 0.82" in response. Returns -1.0 when no parseable score is found.

#### `void removeObserver(const IIngestionQualityObserver *observer)`
- Source: `include/ingestion/ingestion_quality_judge.h`:261
- Brief: Remove Observer.
- Parameters:
  - `observer` (const IIngestionQualityObserver *): Input parameter.
- Details: observer Input parameter.

#### `void setConfig(const IngestionJudgeConfig &cfg)`
- Source: `include/ingestion/ingestion_quality_judge.h`:256
- Brief: Set Config.
- Parameters:
  - `cfg` (const IngestionJudgeConfig &): Input parameter.
- Details: cfg Input parameter. Implements setConfig without additional internal calls.

#### `~IngestionQualityJudge()`
- Source: `include/ingestion/ingestion_quality_judge.h`:223
- Brief: n/a
- Parameters: none

### themis::ingestion::IngestionReport

#### `IngestionReport()=default`
- Source: `include/ingestion/ingestion_manager.h`:538
- Brief: n/a
- Parameters: none

### themis::ingestion::IngestionSinkBundle

#### `Result< void > writeAll(const BaseEntitySet &entity_set, const VectorWriteContext &context) const`
- Source: `include/ingestion/ingestion_sinks.h`:364
- Brief: Write entity_set to all configured (non-null) sinks.
- Parameters:
  - `entity_set` (const BaseEntitySet &): Assembled entities, vectors, and source identity to publish.
  - `context` (const VectorWriteContext &): Authoritative tenant and target collection for the operation. The same target collection is passed to the document sink; persistent vector writers require a valid owner context.
- Return: Success only when every applicable sink succeeds. On partial failure, the result contains the first sink's error code and a bounded, per-sink outcome summary (at most 256 bytes per backend error message); successful writes remain effective unless the concrete backend provides its own rollback. A bundle with no applicable sink returns an error instead of reporting a successful no-op.
- Details: Each configured sink is attempted at most once, in graph, vector, document order. Empty vector chunks skip the vector sink. A failure does not prevent later sinks from being attempted and does not roll back writes already completed by another sink. entity_set Assembled entities, vectors, and source identity to publish. context Authoritative tenant and target collection for the operation. The same target collection is passed to the document sink; persistent vector writers require a valid owner context. Success only when every applicable sink succeeds. On partial failure, the result contains the first sink's error code and a bounded, per-sink outcome summary (at most 256 bytes per backend error message); successful writes remain effective unless the concrete backend provides its own rollback. A bundle with no applicable sink returns an error instead of reporting a successful no-op. IngestionSinkBundle is not a cross-sink transaction. Callers must treat an error as a potentially partial commit and reconcile by the documented source/chunk/document identities.

### themis::ingestion::IngestionStats

#### `IngestionStats()=default`
- Source: `include/ingestion/ingestion_manager.h`:490
- Brief: n/a
- Parameters: none

#### `void addError(IngestionErrorCode code, IngestionErrorSeverity severity, const std::string &message, const std::string &source_id="", const std::string &details="")`
- Source: `include/ingestion/ingestion_manager.h`:493
- Brief: Record a structured error and update backward-compat field.
- Parameters:
  - `code` (IngestionErrorCode): n/a
  - `severity` (IngestionErrorSeverity): n/a
  - `message` (const std::string &): n/a
  - `source_id` (const std::string &): n/a
  - `details` (const std::string &): n/a

### themis::ingestion::KafkaConnector

#### `KafkaConnector()`
- Source: `include/ingestion/kafka_connector.h`:83
- Brief: n/a
- Parameters: none

#### `KafkaConnector(const KafkaConnector &)=delete`
- Source: `include/ingestion/kafka_connector.h`:87
- Brief: n/a
- Parameters:
  - `<unnamed>` (const KafkaConnector &): n/a

#### `size_t getDocumentCount() const override`
- Source: `include/ingestion/kafka_connector.h`:109
- Brief: Returns 0 – Kafka topics do not expose a reliable total count.
- Parameters: none

#### `IngestionStats ingest(const std::string &target_collection, ProgressCallback progress_callback) override`
- Source: `include/ingestion/kafka_connector.h`:121
- Brief: Consume messages from the configured topic and ingest them.
- Parameters:
  - `target_collection` (const std::string &): Input parameter.
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: Ingest. Polls the Kafka consumer until max_messages is reached or no new messages arrive within poll_timeout_ms. Each message payload is extracted as a document and accumulated in the returned statistics. When THEMIS_ENABLE_KAFKA is not defined, returns immediately with a CONNECTOR_NOT_SUPPORTED error. target_collection Input parameter. progress_callback Input parameter. Return value. Implements ingest without additional internal calls.

#### `bool initialize(const SourceConfig &config) override`
- Source: `include/ingestion/kafka_connector.h`:96
- Brief: Initialize the connector from a source configuration.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: true on success
- Details: Initialize. config Must have type == SourceType::KAFKA; location is the comma-separated broker list. true on success config Input parameter. True when the operation succeeds. Implements initialize without additional internal calls.

#### `bool isAvailable() const override`
- Source: `include/ingestion/kafka_connector.h`:104
- Brief: Check whether the Kafka broker(s) are reachable.
- Parameters: none
- Details: Performs a lightweight metadata request. Returns false when THEMIS_ENABLE_KAFKA is not defined.

#### `KafkaConnector & operator=(const KafkaConnector &)=delete`
- Source: `include/ingestion/kafka_connector.h`:88
- Brief: n/a
- Parameters:
  - `<unnamed>` (const KafkaConnector &): n/a

#### `void setCheckpointStore(std::shared_ptr< CheckpointStore > store)`
- Source: `include/ingestion/kafka_connector.h`:147
- Brief: Inject a checkpoint store so that ThemisDB checkpoints and Kafka consumer-group offsets are committed in the correct order.
- Parameters:
  - `store` (std::shared_ptr< CheckpointStore >): Input parameter.
- Details: Set Checkpoint Store. When set, ingest() writes the ThemisDB checkpoint via the store before calling rd_kafka_consumer_close() (which commits Kafka offsets). This guarantees at-least-once delivery semantics: ThemisDB checkpoint written → database knows documents were processed. Kafka offsets committed → broker will not re-deliver messages. If the process crashes between steps 1 and 2, Kafka re-delivers the messages and ThemisDB deduplicates them via the checkpoint. The IngestionManager automatically injects the shared store whenever incremental mode is active. store Shared checkpoint store; pass nullptr to disable. store Input parameter. Calls: std::move().

#### `void setMessageBatchProvider(KafkaMessageFn fn)`
- Source: `include/ingestion/kafka_connector.h`:165
- Brief: Inject a Kafka message-batch provider.
- Parameters:
  - `fn` (KafkaMessageFn): Input parameter.
- Details: Set Message Batch Provider. When set, every Kafka poll that would normally be performed via librdkafka is replaced by a call to fn. Pass an empty KafkaMessageFn{} to restore the real librdkafka consumer. fn Input parameter. Calls: setMessageFetchForTesting(), std::move().

#### `void setMessageFetchForTesting(KafkaMessageFn fn)`
- Source: `include/ingestion/kafka_connector.h`:166
- Brief: Set Message Fetch For Testing.
- Parameters:
  - `fn` (KafkaMessageFn): Input parameter.
- Details: fn Input parameter. Calls: setMessageBatchProvider(), std::move().

#### `void setRetryConfig(const RetryConfig &config)`
- Source: `include/ingestion/kafka_connector.h`:127
- Brief: Configure retry behaviour for this connector.
- Parameters:
  - `config` (const RetryConfig &): Input parameter.
- Details: Set Retry Config. config Input parameter. Implements setRetryConfig without additional internal calls.

#### `~KafkaConnector() override`
- Source: `include/ingestion/kafka_connector.h`:84
- Brief: n/a
- Parameters: none

### themis::ingestion::KafkaConnector::Impl

#### `Impl()=default`
- Source: `src/ingestion/kafka_connector.cpp`:78
- Brief: n/a
- Parameters: none

#### `void destroyConsumer()`
- Source: `src/ingestion/kafka_connector.cpp`:558
- Brief: Destroy Consumer.
- Parameters: none
- Details: Implements destroyConsumer without additional internal calls.

#### `std::string extractText(const std::string &payload) const`
- Source: `src/ingestion/kafka_connector.cpp`:564
- Brief: n/a
- Parameters:
  - `payload` (const std::string &): n/a

#### `void finaliseStats(IngestionStats &stats, const std::chrono::steady_clock::time_point &start) const`
- Source: `src/ingestion/kafka_connector.cpp`:588
- Brief: n/a
- Parameters:
  - `stats` (IngestionStats &): n/a
  - `start` (const std::chrono::steady_clock::time_point &): n/a

#### `size_t getDocumentCount() const`
- Source: `src/ingestion/kafka_connector.cpp`:171
- Brief: n/a
- Parameters: none

#### `IngestionStats ingest(const std::string &, ProgressCallback progress_callback)`
- Source: `src/ingestion/kafka_connector.cpp`:183
- Brief: Ingest.
- Parameters:
  - `<unnamed>` (const std::string &): n/a
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: param Input parameter. progress_callback Input parameter. Return value. Calls: std::chrono::steady_clock::now(), empty(), addError(), ingestFromMock(), finaliseStats(), ingestFromKafka().

#### `void ingestFromMock(IngestionStats &stats, ProgressCallback &progress_callback)`
- Source: `src/ingestion/kafka_connector.cpp`:289
- Brief: Ingest From Mock.
- Parameters:
  - `stats` (IngestionStats &): Input/output parameter.
  - `progress_callback` (ProgressCallback &): Input/output parameter.
- Details: stats Input/output parameter. progress_callback Input/output parameter. Calls: message_fn_(), empty(), extractText(), size(), progress_callback(), std::to_string(), addError(), std::string().

#### `bool initialize(const SourceConfig &config)`
- Source: `src/ingestion/kafka_connector.cpp`:89
- Brief: Initialize.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: True when the operation succeeds.
- Details: config Input parameter. True when the operation succeeds. Calls: find(), end(), opt(), count(), at(), std::stoi(), std::stoull(), empty().

#### `bool isAvailable() const`
- Source: `src/ingestion/kafka_connector.cpp`:136
- Brief: n/a
- Parameters: none

#### `void setCheckpointStore(std::shared_ptr< CheckpointStore > store)`
- Source: `src/ingestion/kafka_connector.cpp`:237
- Brief: Set Checkpoint Store.
- Parameters:
  - `store` (std::shared_ptr< CheckpointStore >): Input parameter.
- Details: store Input parameter. Calls: std::move().

#### `void setMessageFetchForTesting(KafkaMessageFn fn)`
- Source: `src/ingestion/kafka_connector.cpp`:231
- Brief: Set Message Fetch For Testing.
- Parameters:
  - `fn` (KafkaMessageFn): Input parameter.
- Details: fn Input parameter. Calls: std::move().

#### `void setRetryConfig(const RetryConfig &c)`
- Source: `src/ingestion/kafka_connector.cpp`:225
- Brief: Set Retry Config.
- Parameters:
  - `c` (const RetryConfig &): Input parameter.
- Details: c Input parameter. Implements setRetryConfig without additional internal calls.

#### `void writeCheckpoint(size_t processed_count)`
- Source: `src/ingestion/kafka_connector.cpp`:247
- Brief: -------------------------------------------------------------------- Write a ThemisDB-level checkpoint for this source via the injected store.
- Parameters:
  - `processed_count` (size_t): Input parameter.
- Details: processed_count Input parameter. Called before Kafka offsets are committed (rd_kafka_consumer_close) so that the ThemisDB checkpoint is always written before Kafka forgets the messages, ensuring at-least-once delivery semantics. -------------------------------------------------------------------- Calls: std::chrono::system_clock::now(), std::chrono::system_clock::to_time_t(), gmtime_s(), gmtime_r(), std::strftime(), write().

#### `~Impl()`
- Source: `src/ingestion/kafka_connector.cpp`:79
- Brief: n/a
- Parameters: none

### themis::ingestion::LeaderLease

#### `bool isValid() const`
- Source: `include/ingestion/ingestion_coordinator.h`:197
- Brief: n/a
- Parameters: none
- Return: true when the lease is currently valid
- Details: true when the lease is currently valid

### themis::ingestion::LegalEntityExport

#### `LegalEntityExport()=default`
- Source: `include/ingestion/legal_domain.h`:338
- Brief: n/a
- Parameters: none

#### `std::string buildNTriples(const BaseEntitySet &es, const std::string &base) const`
- Source: `include/ingestion/legal_domain.h`:369
- Brief: n/a
- Parameters:
  - `es` (const BaseEntitySet &): n/a
  - `base` (const std::string &): n/a

#### `std::string buildTurtle(const BaseEntitySet &es, const std::string &base) const`
- Source: `include/ingestion/legal_domain.h`:367
- Brief: n/a
- Parameters:
  - `es` (const BaseEntitySet &): n/a
  - `base` (const std::string &): n/a

#### `std::string escapeIriComponent(const std::string &s)`
- Source: `include/ingestion/legal_domain.h`:365
- Brief: Escape Iri Component.
- Parameters:
  - `s` (const std::string &): Input parameter.
- Return: Return value.
- Details: s Input parameter. Return value. Calls: reserve(), size(), find(), std::snprintf().

#### `std::string escapeTurtleLiteral(const std::string &s)`
- Source: `include/ingestion/legal_domain.h`:366
- Brief: Escape Turtle Literal.
- Parameters:
  - `s` (const std::string &): Input parameter.
- Return: Return value.
- Details: s Input parameter. Return value. Calls: reserve(), size().

#### `nlohmann::json exportJsonLd(const BaseEntitySet &entity_set, const std::string &base_iri="https://themisdb.io/legal/") const`
- Source: `include/ingestion/legal_domain.h`:347
- Brief: Export entity set as JSON-LD.
- Parameters:
  - `entity_set` (const BaseEntitySet &): Assembled entities and relations.
  - `base_iri` (const std::string &): Optional base IRI override.
- Return: JSON-LD document as nlohmann::json.
- Details: entity_set Assembled entities and relations. base_iri Optional base IRI override. JSON-LD document as nlohmann::json.

#### `std::string exportRdf(const BaseEntitySet &entity_set, RdfFormat format=RdfFormat::TURTLE, const std::string &base_iri="https://themisdb.io/legal/") const`
- Source: `include/ingestion/legal_domain.h`:359
- Brief: Export entity set as RDF (Turtle or N-Triples).
- Parameters:
  - `entity_set` (const BaseEntitySet &): Assembled entities and relations.
  - `format` (RdfFormat): Output serialisation format.
  - `base_iri` (const std::string &): Optional base IRI override.
- Return: Serialised RDF string.
- Details: entity_set Assembled entities and relations. format Output serialisation format. base_iri Optional base IRI override. Serialised RDF string.

### themis::ingestion::LegalExtractionResult

#### `LegalExtractionResult()`
- Source: `include/ingestion/semantic_validator.h`:186
- Brief: n/a
- Parameters: none

### themis::ingestion::LegalIngestionConfig

#### `LegalIngestionConfig()=default`
- Source: `include/ingestion/ingestion_manager.h`:784
- Brief: n/a
- Parameters: none

#### `bool isEnabled() const`
- Source: `include/ingestion/ingestion_manager.h`:787
- Brief: Returns true when the pipeline is active.
- Parameters: none

### themis::ingestion::LegalLlmAdapter

#### `LegalLlmAdapter()`
- Source: `include/ingestion/llm_adapter.h`:106
- Brief: Default constructor — uses NullTextGenerationBackend. isLlmAvailable() returns false; regex fallback is active.
- Parameters: none

#### `LegalLlmAdapter(LegalLlmAdapter &&) noexcept`
- Source: `include/ingestion/llm_adapter.h`:122
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapter &&): n/a

#### `LegalLlmAdapter(const LegalLlmAdapter &)=delete`
- Source: `include/ingestion/llm_adapter.h`:120
- Brief: n/a
- Parameters:
  - `<unnamed>` (const LegalLlmAdapter &): n/a

#### `LegalLlmAdapter(std::shared_ptr< ITextGenerationBackend > backend)`
- Source: `include/ingestion/llm_adapter.h`:115
- Brief: Construct with an externally owned backend (injection).
- Parameters:
  - `backend` (std::shared_ptr< ITextGenerationBackend >): Shared pointer to any ITextGenerationBackend. Must not be null; pass a NullTextGenerationBackend explicitly when no LLM is desired.
- Details: backend Shared pointer to any ITextGenerationBackend. Must not be null; pass a NullTextGenerationBackend explicitly when no LLM is desired.

#### `DeonticExtractor buildExtractor(double confidence_threshold=0.75) const`
- Source: `include/ingestion/llm_adapter.h`:187
- Brief: Build a DeonticExtractor pre-configured with this adapter.
- Parameters:
  - `confidence_threshold` (double): Confidence threshold for the extractor
- Return: Configured DeonticExtractor
- Details: Convenience factory that creates a DeonticExtractor and injects the LLM extractor function (when available) in one step. confidence_threshold Confidence threshold for the extractor Configured DeonticExtractor

#### `DeonticExtractor::ExtractorFn buildExtractorFn() const`
- Source: `include/ingestion/llm_adapter.h`:176
- Brief: Build a DeonticExtractor::ExtractorFn for the configured model.
- Parameters: none
- Return: ExtractorFn (may be empty in Phase 1 / when no model is set)
- Throws:
  - std::runtime_error: if config_.model_path is set but the model file is not readable
- Details: Phase 1: returns an empty ExtractorFn{} when no LLM is available. Callers should check if (fn) before passing to setExtractorFn(). Phase 2: returns a callable that sends the text to the llama.cpp inference engine with a structured German legal extraction prompt and parses the JSON response into a DeonticExtraction. Throws when a model path is explicitly configured but the file cannot be opened. This keeps misconfigured deployments fail-closed instead of silently degrading to regex extraction. The returned function captures the model configuration by value so it remains valid independently of the LegalLlmAdapter instance lifetime. ExtractorFn (may be empty in Phase 1 / when no model is set) std::runtime_error if config_.model_path is set but the model file is not readable

#### `std::string buildPrompt(const std::string &text)`
- Source: `include/ingestion/llm_adapter.h`:199
- Brief: Build the extraction prompt for the given text.
- Parameters:
  - `text` (const std::string &): n/a
- Details: Returns a structured prompt suitable for instruction-tuned models. The prompt is in German to leverage legal-domain knowledge.

#### `const LlmAdapterConfig & getConfig() const`
- Source: `include/ingestion/llm_adapter.h`:140
- Brief: Return the current LLM configuration.
- Parameters: none

#### `bool isLlmAvailable() const`
- Source: `include/ingestion/llm_adapter.h`:153
- Brief: Check whether a real LLM backend is available.
- Parameters: none
- Return: true if a configured model file is readable or the injected backend reports that it is ready for inference
- Details: When a model_path is configured, this validates that the referenced model file is accessible for reading. Without a configured model path, the check delegates to ITextGenerationBackend::isAvailable() on the injected backend. true if a configured model file is readable or the injected backend reports that it is ready for inference

#### `LegalLlmAdapter & operator=(LegalLlmAdapter &&) noexcept`
- Source: `include/ingestion/llm_adapter.h`:123
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalLlmAdapter &&): n/a

#### `LegalLlmAdapter & operator=(const LegalLlmAdapter &)=delete`
- Source: `include/ingestion/llm_adapter.h`:121
- Brief: n/a
- Parameters:
  - `<unnamed>` (const LegalLlmAdapter &): n/a

#### `DeonticExtraction parseLlmResponse(const std::string &llm_response)`
- Source: `include/ingestion/llm_adapter.h`:222
- Brief: Parse a JSON response from the LLM into a DeonticExtraction.
- Parameters:
  - `llm_response` (const std::string &): Raw LLM output string
- Return: Populated DeonticExtraction
- Details: Expected JSON format: { "deontic_category":"obligation", "confidence":0.92, "entities":[ {"type":"person_role","value":"Betreiber"}, {"type":"law_reference","value":"§4Abs.1"} ], "obligations":[ {"actor":"Betreiber","action":"Genehmigungeinholen","condition":""} ] } llm_response Raw LLM output string Populated DeonticExtraction

#### `void setConfig(const LlmAdapterConfig &config)`
- Source: `include/ingestion/llm_adapter.h`:135
- Brief: Set the LLM configuration.
- Parameters:
  - `config` (const LlmAdapterConfig &): Input parameter.
- Details: Set Config. Must be called before buildExtractorFn(). Calling this after the extractor function has been built does not affect already-created extractor functions; call buildExtractorFn() again to pick up the new configuration. config LLM model and adapter configuration config Input parameter. Implements setConfig without additional internal calls.

#### `~LegalLlmAdapter()`
- Source: `include/ingestion/llm_adapter.h`:117
- Brief: n/a
- Parameters: none

### themis::ingestion::LegalProvision

#### `LegalProvision()`
- Source: `include/ingestion/semantic_validator.h`:170
- Brief: n/a
- Parameters: none

### themis::ingestion::LegalReference

#### `LegalReference()=default`
- Source: `include/ingestion/agentic_reference_validator.h`:44
- Brief: n/a
- Parameters: none

#### `LegalReference(std::string raw, std::string law, std::string sec, std::string sub="", std::string it="")`
- Source: `include/ingestion/agentic_reference_validator.h`:45
- Brief: n/a
- Parameters:
  - `raw` (std::string): n/a
  - `law` (std::string): n/a
  - `sec` (std::string): n/a
  - `sub` (std::string): n/a
  - `it` (std::string): n/a

#### `std::string canonicalId() const`
- Source: `include/ingestion/agentic_reference_validator.h`:52
- Brief: Returns a canonical identifier string for this reference.
- Parameters: none

### themis::ingestion::LlmAdapterConfig

#### `LlmAdapterConfig()=default`
- Source: `include/ingestion/llm_adapter.h`:46
- Brief: n/a
- Parameters: none

#### `LlmAdapterConfig(std::string model, std::string adapter="", double temp=0.1)`
- Source: `include/ingestion/llm_adapter.h`:47
- Brief: n/a
- Parameters:
  - `model` (std::string): n/a
  - `adapter` (std::string): n/a
  - `temp` (double): n/a

#### `bool hasAdapter() const`
- Source: `include/ingestion/llm_adapter.h`:56
- Brief: Returns true when a LoRA adapter path has been set.
- Parameters: none

#### `bool hasModel() const`
- Source: `include/ingestion/llm_adapter.h`:53
- Brief: Returns true when a model path has been set.
- Parameters: none

### themis::ingestion::NodeInfo

#### `NodeInfo()=default`
- Source: `include/ingestion/ingestion_coordinator.h`:137
- Brief: n/a
- Parameters: none

#### `NodeInfo(const std::string &id, const std::string &addr="", bool local=true)`
- Source: `include/ingestion/ingestion_coordinator.h`:138
- Brief: n/a
- Parameters:
  - `id` (const std::string &): n/a
  - `addr` (const std::string &): n/a
  - `local` (bool): n/a

### themis::ingestion::NullEmbeddingBackend

#### `NullEmbeddingBackend(int dims=768)`
- Source: `include/ingestion/inference_backend.h`:289
- Brief: Construct with embedding dimensionality (default: 768).
- Parameters:
  - `dims` (int): n/a

#### `std::mutex & availabilityFnMutex()`
- Source: `include/ingestion/inference_backend.h`:336
- Brief: n/a
- Parameters: none

#### `AvailabilityFn & availabilityFnStorage()`
- Source: `include/ingestion/inference_backend.h`:340
- Brief: n/a
- Parameters: none

#### `std::string description() const override`
- Source: `include/ingestion/inference_backend.h`:323
- Brief: Human-readable backend description for logging.
- Parameters: none
- Details: Example: "multilingual-E5-base ONNX (768-d)"

#### `int dimensions() const override`
- Source: `include/ingestion/inference_backend.h`:307
- Brief: Number of dimensions in the embedding vector.
- Parameters: none

#### `std::vector< float > embed(const std::string &text) override`
- Source: `include/ingestion/inference_backend.h`:291
- Brief: Compute a dense embedding for text.
- Parameters:
  - `text` (const std::string &): Input text snippet (UTF-8).
- Return: Dense embedding vector of dimensions() floats. Returns an empty vector on error; callers should check isAvailable() before calling.
- Details: text Input text snippet (UTF-8). Dense embedding vector of dimensions() floats. Returns an empty vector on error; callers should check isAvailable() before calling.

#### `std::mutex & embedFnMutex()`
- Source: `include/ingestion/inference_backend.h`:328
- Brief: n/a
- Parameters: none

#### `EmbedFn & embedFnStorage()`
- Source: `include/ingestion/inference_backend.h`:332
- Brief: n/a
- Parameters: none

#### `bool isAvailable() const override`
- Source: `include/ingestion/inference_backend.h`:308
- Brief: Return true when the backend is ready for inference.
- Parameters: none

#### `void setAvailabilityFn(AvailabilityFn fn)`
- Source: `include/ingestion/inference_backend.h`:283
- Brief: n/a
- Parameters:
  - `fn` (AvailabilityFn): n/a

#### `void setEmbedFn(EmbedFn fn)`
- Source: `include/ingestion/inference_backend.h`:279
- Brief: n/a
- Parameters:
  - `fn` (EmbedFn): n/a

### themis::ingestion::NullTensorDecompositionBackend

#### `TensorCoreRecord decompose(const std::vector< float > &, const std::string &chunk_id, const std::string &source_file_id, double, std::size_t) override`
- Source: `include/ingestion/inference_backend.h`:485
- Brief: Decompose a dense embedding vector into TT-format.
- Parameters:
  - `embedding` (const std::vector< float > &): Dense float32 embedding from a prior chunk_embed step.
  - `chunk_id` (const std::string &): Identifier linking result to the originating chunk.
  - `source_file_id` (const std::string &): SHA-256 digest of the originating file.
  - `epsilon` (double): Relative reconstruction error tolerance ε ∈ (0, 1]. Passed directly to TensorTrainDecomposer.
  - `max_rank` (std::size_t): Hard bond-dimension cap (0 = no cap).
- Return: Populated TensorCoreRecord. On error, returns a record with empty serialized_train so callers can degrade gracefully.
- Details: embedding Dense float32 embedding from a prior chunk_embed step. chunk_id Identifier linking result to the originating chunk. source_file_id SHA-256 digest of the originating file. epsilon Relative reconstruction error tolerance ε ∈ (0, 1]. Passed directly to TensorTrainDecomposer. max_rank Hard bond-dimension cap (0 = no cap). Populated TensorCoreRecord. On error, returns a record with empty serialized_train so callers can degrade gracefully.

#### `std::string description() const override`
- Source: `include/ingestion/inference_backend.h`:504
- Brief: Human-readable description of the backend for logging.
- Parameters: none
- Details: Example: "TensorIngestionBridge → TensorTrainDecomposer (ε=0.01)"

#### `bool isAvailable() const override`
- Source: `include/ingestion/inference_backend.h`:503
- Brief: Return true when the backend is configured and operational.
- Parameters: none

#### `bool shouldDecompose(const std::vector< float > &, double) const override`
- Source: `include/ingestion/inference_backend.h`:498
- Brief: κ-gate: estimate whether decomposition is worthwhile.
- Parameters:
  - `embedding` (const std::vector< float > &): The dense vector to probe.
  - `min_kappa` (double): Minimum compression ratio to justify decomposition. Default: 1.3 (boundary from TT boundary analysis).
- Details: Returns true when the pilot compressibility estimate κ ≥ min_kappa. Implementations are permitted to use a randomised approximation. embedding The dense vector to probe. min_kappa Minimum compression ratio to justify decomposition. Default: 1.3 (boundary from TT boundary analysis).

### themis::ingestion::NullTextGenerationBackend

#### `std::mutex & availabilityFnMutex()`
- Source: `include/ingestion/inference_backend.h`:203
- Brief: n/a
- Parameters: none

#### `AvailabilityFn & availabilityFnStorage()`
- Source: `include/ingestion/inference_backend.h`:207
- Brief: n/a
- Parameters: none

#### `std::string description() const override`
- Source: `include/ingestion/inference_backend.h`:192
- Brief: Human-readable description of the backend for logging.
- Parameters: none
- Details: Example: "llama.cpp/mistral-7b-Q4_K_M + legal-lora-v2"

#### `std::string generate(const std::string &prompt, int max_tokens, double temperature, const std::string &lora_adapter) override`
- Source: `include/ingestion/inference_backend.h`:158
- Brief: Generate text from a prompt.
- Parameters:
  - `prompt` (const std::string &): The full prompt string (already assembled by caller).
  - `max_tokens` (int): Maximum number of tokens to generate.
  - `temperature` (double): Sampling temperature (lower = more deterministic).
  - `lora_adapter` (const std::string &): Optional LoRA adapter identifier / path. Empty string means no adapter.
- Return: Generated text. On unrecoverable error, implementations SHOULD return an empty string rather than throwing, so the ingestion pipeline can degrade gracefully. Exceptions are caught and wrapped by LegalLlmAdapter.
- Details: prompt The full prompt string (already assembled by caller). max_tokens Maximum number of tokens to generate. temperature Sampling temperature (lower = more deterministic). lora_adapter Optional LoRA adapter identifier / path. Empty string means no adapter. Generated text. On unrecoverable error, implementations SHOULD return an empty string rather than throwing, so the ingestion pipeline can degrade gracefully. Exceptions are caught and wrapped by LegalLlmAdapter.

#### `std::mutex & generateFnMutex()`
- Source: `include/ingestion/inference_backend.h`:195
- Brief: n/a
- Parameters: none

#### `GenerateFn & generateFnStorage()`
- Source: `include/ingestion/inference_backend.h`:199
- Brief: n/a
- Parameters: none

#### `bool isAvailable() const override`
- Source: `include/ingestion/inference_backend.h`:177
- Brief: Check whether a real backend is available at this moment.
- Parameters: none
- Details: Returns true when the underlying backend is configured and ready for inference (e.g. model loaded, GPU memory available). Returns false during warm-up or when the model has not been configured.

#### `void setAvailabilityFn(AvailabilityFn fn)`
- Source: `include/ingestion/inference_backend.h`:153
- Brief: n/a
- Parameters:
  - `fn` (AvailabilityFn): n/a

#### `void setGenerateFn(GenerateFn fn)`
- Source: `include/ingestion/inference_backend.h`:149
- Brief: n/a
- Parameters:
  - `fn` (GenerateFn): n/a

### themis::ingestion::NullTokenManager

#### `NullTokenManager()=default`
- Source: `include/ingestion/oauth_token_manager.h`:154
- Brief: n/a
- Parameters: none

#### `std::string getAccessToken() override`
- Source: `include/ingestion/oauth_token_manager.h`:157
- Brief: Returns the current access token, refreshing if necessary.
- Parameters: none
- Throws:
  - OAuthRefreshExpiredError: when the refresh token has expired (401).
  - std::runtime_error: on persistent refresh failures.
- Details: If the token expires within 60 seconds, a refresh is triggered first. OAuthRefreshExpiredError when the refresh token has expired (401). std::runtime_error on persistent refresh failures.

#### `std::string getBearerAuthorizationHeader() override`
- Source: `include/ingestion/oauth_token_manager.h`:159
- Brief: Returns the current access token as a Bearer authorization header value.
- Parameters: none
- Details: Format: "Bearer <access_token>"

#### `void refreshToken() override`
- Source: `include/ingestion/oauth_token_manager.h`:158
- Brief: Force an immediate token refresh.
- Parameters: none
- Throws:
  - OAuthRefreshExpiredError: on 401 from the token endpoint.
  - std::runtime_error: on persistent failures after retries.
- Details: OAuthRefreshExpiredError on 401 from the token endpoint. std::runtime_error on persistent failures after retries.

#### `~NullTokenManager() override=default`
- Source: `include/ingestion/oauth_token_manager.h`:155
- Brief: n/a
- Parameters: none

### themis::ingestion::OAuthConfig

#### `OAuthConfig()=default`
- Source: `include/ingestion/ingestion_manager.h`:469
- Brief: n/a
- Parameters: none

#### `bool isRefreshable() const`
- Source: `include/ingestion/ingestion_manager.h`:472
- Brief: Returns true when a token refresh can be attempted.
- Parameters: none

### themis::ingestion::OAuthRefreshExpiredError

#### `OAuthRefreshExpiredError(const std::string &msg="OAuth refresh token expired")`
- Source: `include/ingestion/oauth_token_manager.h`:32
- Brief: n/a
- Parameters:
  - `msg` (const std::string &): n/a

### themis::ingestion::OAuthTokenManager

#### `OAuthTokenManager(OAuthConfig config, std::optional< OAuthHttpPostFn > http_post=std::nullopt)`
- Source: `include/ingestion/oauth_token_manager.h`:111
- Brief: Construct with OAuth configuration.
- Parameters:
  - `config` (OAuthConfig): OAuth endpoint / credentials configuration.
  - `http_post` (std::optional< OAuthHttpPostFn >): Injectable HTTP POST function (defaults to real libcurl).
- Details: config OAuth endpoint / credentials configuration. http_post Injectable HTTP POST function (defaults to real libcurl).

#### `OAuthTokenManager(const OAuthTokenManager &)=delete`
- Source: `include/ingestion/oauth_token_manager.h`:117
- Brief: n/a
- Parameters:
  - `<unnamed>` (const OAuthTokenManager &): n/a

#### `std::pair< int, std::string > doHttpPost(const std::string &body)`
- Source: `include/ingestion/oauth_token_manager.h`:140
- Brief: n/a
- Parameters:
  - `body` (const std::string &): n/a

#### `std::string getAccessToken() override`
- Source: `include/ingestion/oauth_token_manager.h`:120
- Brief: Get Access Token.
- Parameters: none
- Return: Return value.
- Throws:
  - OAuthRefreshExpiredError: if an error occurs.
  - std::runtime_error: if an error occurs.
- Details: Return value. OAuthRefreshExpiredError if an error occurs. std::runtime_error if an error occurs. Calls: lock(), isNearExpiry(), doHttpPost(), jitter(), THEMIS_WARN(), std::this_thread::sleep_for(), std::chrono::milliseconds(), std::to_string().

#### `std::string getBearerAuthorizationHeader() override`
- Source: `include/ingestion/oauth_token_manager.h`:122
- Brief: Get Bearer Authorization Header.
- Parameters: none
- Return: Return value.
- Details: Return value. Calls: getAccessToken().

#### `std::chrono::system_clock::time_point getExpiryTime() const`
- Source: `include/ingestion/oauth_token_manager.h`:125
- Brief: Returns the timestamp when the current access token expires.
- Parameters: none

#### `bool isNearExpiry() const`
- Source: `include/ingestion/oauth_token_manager.h`:139
- Brief: n/a
- Parameters: none

#### `OAuthTokenManager & operator=(const OAuthTokenManager &)=delete`
- Source: `include/ingestion/oauth_token_manager.h`:118
- Brief: n/a
- Parameters:
  - `<unnamed>` (const OAuthTokenManager &): n/a

#### `void parseTokenResponse(const std::string &body)`
- Source: `include/ingestion/oauth_token_manager.h`:141
- Brief: Parse Token Response.
- Parameters:
  - `body` (const std::string &): Input parameter.
- Throws:
  - std::runtime_error: if an error occurs.
- Details: body Input parameter. std::runtime_error if an error occurs. Calls: json::parse(), contains(), value(), clock::now(), std::chrono::seconds(), THEMIS_INFO(), THEMIS_ERROR(), what().

#### `void refreshToken() override`
- Source: `include/ingestion/oauth_token_manager.h`:121
- Brief: Refresh Token.
- Parameters: none
- Throws:
  - OAuthRefreshExpiredError: if an error occurs.
  - std::runtime_error: if an error occurs.
- Details: OAuthRefreshExpiredError if an error occurs. std::runtime_error if an error occurs. Calls: lock(), doHttpPost(), jitter(), THEMIS_WARN(), std::this_thread::sleep_for(), std::chrono::milliseconds(), std::to_string(), parseTokenResponse().

#### `void setTokenForTesting(const std::string &access_token, const std::string &refresh_token, std::chrono::system_clock::time_point expiry)`
- Source: `include/ingestion/oauth_token_manager.h`:128
- Brief: Direct token injection (for testing).
- Parameters:
  - `access_token` (const std::string &): Input parameter.
  - `refresh_token` (const std::string &): Input parameter.
  - `expiry` (std::chrono::system_clock::time_point): Input parameter.
- Details: Set Token For Testing. access_token Input parameter. refresh_token Input parameter. expiry Input parameter.

#### `~OAuthTokenManager() override=default`
- Source: `include/ingestion/oauth_token_manager.h`:115
- Brief: n/a
- Parameters: none

### themis::ingestion::OCRConfig

#### `OCRConfig()=default`
- Source: `include/ingestion/filesystem_ingester.h`:117
- Brief: n/a
- Parameters: none

### themis::ingestion::ObjectStorageConnector

#### `ObjectStorageConnector()`
- Source: `include/ingestion/object_storage_connector.h`:94
- Brief: n/a
- Parameters: none

#### `ObjectStorageConnector(const ObjectStorageConnector &)=delete`
- Source: `include/ingestion/object_storage_connector.h`:98
- Brief: n/a
- Parameters:
  - `<unnamed>` (const ObjectStorageConnector &): n/a

#### `size_t getDocumentCount() const override`
- Source: `include/ingestion/object_storage_connector.h`:122
- Brief: Returns 0 — object counts are not cheaply available without a full bucket listing.
- Parameters: none

#### `IngestionStats ingest(const std::string &target_collection, ProgressCallback progress_callback) override`
- Source: `include/ingestion/object_storage_connector.h`:135
- Brief: List objects in the bucket and ingest each one as a document.
- Parameters:
  - `target_collection` (const std::string &): Input parameter.
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: Ingest. For each listed object key the connector downloads the object body, extracts text (plain text, or the configured text_field from a JSON object), and accumulates statistics. Pagination continues until all objects under the prefix have been processed or max_keys is reached. When neither a test mock nor a provider SDK is available, returns immediately with a CONNECTOR_NOT_SUPPORTED error. target_collection Input parameter. progress_callback Input parameter. Return value. Implements ingest without additional internal calls.

#### `bool initialize(const SourceConfig &config) override`
- Source: `include/ingestion/object_storage_connector.h`:107
- Brief: Initialize the connector from a source configuration.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: true on success
- Details: Initialize. config Must have type == SourceType::OBJECT_STORAGE. location is the bucket / container name. true on success config Input parameter. True when the operation succeeds. Implements initialize without additional internal calls.

#### `bool isAvailable() const override`
- Source: `include/ingestion/object_storage_connector.h`:116
- Brief: Check whether the bucket / container is reachable.
- Parameters: none
- Details: Returns true when a test mock is injected. Without a mock the result depends on whether the required provider SDK flag is enabled and the credentials are valid.

#### `ObjectStorageConnector & operator=(const ObjectStorageConnector &)=delete`
- Source: `include/ingestion/object_storage_connector.h`:99
- Brief: n/a
- Parameters:
  - `<unnamed>` (const ObjectStorageConnector &): n/a

#### `void setObjectFetchForTesting(ObjectFetchFn fetch_fn)`
- Source: `include/ingestion/object_storage_connector.h`:178
- Brief: Set Object Fetch For Testing.
- Parameters:
  - `fetch_fn` (ObjectFetchFn): n/a
- Details: fn Input parameter. Calls: setObjectFetchProvider(), std::move().

#### `void setObjectFetchProvider(ObjectFetchFn fetch_fn)`
- Source: `include/ingestion/object_storage_connector.h`:176
- Brief: Set Object Fetch Provider.
- Parameters:
  - `fetch_fn` (ObjectFetchFn): n/a
- Details: fn Input parameter. Calls: setObjectFetchForTesting(), std::move().

#### `void setObjectListForTesting(ObjectListFn list_fn)`
- Source: `include/ingestion/object_storage_connector.h`:177
- Brief: Set Object List For Testing.
- Parameters:
  - `list_fn` (ObjectListFn): n/a
- Details: fn Input parameter. Calls: setObjectListProvider(), std::move().

#### `void setObjectListProvider(ObjectListFn list_fn)`
- Source: `include/ingestion/object_storage_connector.h`:175
- Brief: Inject object-listing and object-fetch providers.
- Parameters:
  - `list_fn` (ObjectListFn): n/a
- Details: Set Object List Provider. When both are set, every cloud API call is replaced by these functions. This is suitable both for tests and for custom production bridges to non-native or out-of-process object-storage backends. Pass empty ObjectListFn{} / ObjectFetchFn{} to restore the real provider path. fn Input parameter. Calls: setObjectListForTesting(), std::move().

#### `void setRetryConfig(const RetryConfig &config)`
- Source: `include/ingestion/object_storage_connector.h`:141
- Brief: Configure retry behaviour for this connector.
- Parameters:
  - `config` (const RetryConfig &): Input parameter.
- Details: Set Retry Config. config Input parameter. Implements setRetryConfig without additional internal calls.

#### `~ObjectStorageConnector() override`
- Source: `include/ingestion/object_storage_connector.h`:95
- Brief: n/a
- Parameters: none

### themis::ingestion::ObjectStorageConnector::Impl

#### `Impl()=default`
- Source: `src/ingestion/object_storage_connector.cpp`:122
- Brief: n/a
- Parameters: none

#### `std::string extractText(const std::string &key, const std::string &body) const`
- Source: `src/ingestion/object_storage_connector.cpp`:304
- Brief: n/a
- Parameters:
  - `key` (const std::string &): n/a
  - `body` (const std::string &): n/a

#### `void finaliseStats(IngestionStats &stats, const std::chrono::steady_clock::time_point &start) const`
- Source: `src/ingestion/object_storage_connector.cpp`:748
- Brief: n/a
- Parameters:
  - `stats` (IngestionStats &): n/a
  - `start` (const std::chrono::steady_clock::time_point &): n/a

#### `size_t getDocumentCount() const`
- Source: `src/ingestion/object_storage_connector.cpp`:205
- Brief: n/a
- Parameters: none

#### `IngestionStats ingest(const std::string &, ProgressCallback progress_callback)`
- Source: `src/ingestion/object_storage_connector.cpp`:217
- Brief: Ingest.
- Parameters:
  - `<unnamed>` (const std::string &): n/a
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: param Input parameter. progress_callback Input parameter. Return value. Calls: std::chrono::steady_clock::now(), empty(), addError(), finaliseStats(), ingestFromMock(), ingestFromS3(), ingestFromGCS(), ingestFromAzure().

#### `void ingestFromMock(IngestionStats &stats, ProgressCallback &progress_callback)`
- Source: `src/ingestion/object_storage_connector.cpp`:335
- Brief: Ingest From Mock.
- Parameters:
  - `stats` (IngestionStats &): Input/output parameter.
  - `progress_callback` (ProgressCallback &): Input/output parameter.
- Details: stats Input/output parameter. progress_callback Input/output parameter. Calls: list_fn_(), empty(), isKeySafe(), addError(), fetch_fn_(), extractText(), size(), progress_callback().

#### `bool initialize(const SourceConfig &config)`
- Source: `src/ingestion/object_storage_connector.cpp`:131
- Brief: Initialize.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: True when the operation succeeds.
- Details: config Input parameter. True when the operation succeeds. Calls: find(), end(), opt(), std::stoull(), empty().

#### `bool isAvailable() const`
- Source: `src/ingestion/object_storage_connector.cpp`:181
- Brief: n/a
- Parameters: none

#### `void setObjectFetchForTesting(ObjectFetchFn fn)`
- Source: `src/ingestion/object_storage_connector.cpp`:298
- Brief: Set Object Fetch For Testing.
- Parameters:
  - `fn` (ObjectFetchFn): Input parameter.
- Details: fn Input parameter. Calls: std::move().

#### `void setObjectListForTesting(ObjectListFn fn)`
- Source: `src/ingestion/object_storage_connector.cpp`:292
- Brief: Set Object List For Testing.
- Parameters:
  - `fn` (ObjectListFn): Input parameter.
- Details: fn Input parameter. Calls: std::move().

#### `void setRetryConfig(const RetryConfig &c)`
- Source: `src/ingestion/object_storage_connector.cpp`:286
- Brief: Set Retry Config.
- Parameters:
  - `c` (const RetryConfig &): Input parameter.
- Details: c Input parameter. Implements setRetryConfig without additional internal calls.

#### `~Impl()=default`
- Source: `src/ingestion/object_storage_connector.cpp`:123
- Brief: n/a
- Parameters: none

### themis::ingestion::QualityGateConfig

#### `QualityGateConfig()=default`
- Source: `include/ingestion/semantic_validator.h`:39
- Brief: n/a
- Parameters: none

#### `QualityGateConfig(std::string name_, std::string desc, double thresh, bool req=false)`
- Source: `include/ingestion/semantic_validator.h`:40
- Brief: n/a
- Parameters:
  - `name_` (std::string): n/a
  - `desc` (std::string): n/a
  - `thresh` (double): n/a
  - `req` (bool): n/a

### themis::ingestion::QualityGateResult

#### `QualityGateResult()`
- Source: `include/ingestion/semantic_validator.h`:97
- Brief: n/a
- Parameters: none

#### `QualityGateResult(std::string n, bool p, std::string r="")`
- Source: `include/ingestion/semantic_validator.h`:98
- Brief: n/a
- Parameters:
  - `n` (std::string): n/a
  - `p` (bool): n/a
  - `r` (std::string): n/a

### themis::ingestion::QuarantineEntry

#### `QuarantineEntry()`
- Source: `include/ingestion/ingestion_manager.h`:523
- Brief: n/a
- Parameters: none

### themis::ingestion::QueueItemSize

#### `std::size_t getSize(const T &item)`
- Source: `include/ingestion/bounded_queue.h`:145
- Brief: Return the approximate memory footprint of an item.
- Parameters:
  - `item` (const T &): n/a
- Details: Default implementation returns sizeof(T). Specializations can override to account for heap allocations within the item.

### themis::ingestion::QueueItemSize< TestItem >

#### `std::size_t getSize(const TestItem &item)`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:64
- Brief: n/a
- Parameters:
  - `item` (const TestItem &): n/a

### themis::ingestion::QueueItemSize< std::string >

#### `std::size_t getSize(const std::string &item)`
- Source: `include/ingestion/bounded_queue.h`:153
- Brief: n/a
- Parameters:
  - `item` (const std::string &): n/a

### themis::ingestion::RateLimitConfig

#### `RateLimitConfig()=default`
- Source: `include/ingestion/ingestion_manager.h`:190
- Brief: n/a
- Parameters: none

### themis::ingestion::RateLimiterPool

#### `RateLimiterPool()=default`
- Source: `include/ingestion/adaptive_rate_limiter.h`:348
- Brief: Construct an empty rate limiter pool.
- Parameters: none

#### `void clear()`
- Source: `include/ingestion/adaptive_rate_limiter.h`:387
- Brief: Clear all rate limiters.
- Parameters: none
- Details: Clear. Calls: lock().

#### `AdaptiveRateLimiter * getLimiter(const std::string &connector_name)`
- Source: `include/ingestion/adaptive_rate_limiter.h`:366
- Brief: Get the rate limiter for a connector.
- Parameters:
  - `connector_name` (const std::string &): Name of the connector.
- Return: Pointer to the rate limiter, or nullptr if not registered
- Details: Get Limiter. connector_name Name of the connector Pointer to the rate limiter, or nullptr if not registered connector_name Name of the connector. Pointer to the result. Calls: lock(), find(), end(), get().

#### `const AdaptiveRateLimiter * getLimiter(const std::string &connector_name) const`
- Source: `include/ingestion/adaptive_rate_limiter.h`:371
- Brief: Get the rate limiter for a connector (const version).
- Parameters:
  - `connector_name` (const std::string &): n/a

#### `std::vector< std::string > listLimiters() const`
- Source: `include/ingestion/adaptive_rate_limiter.h`:382
- Brief: Get list of all registered connector names.
- Parameters: none

#### `AdaptiveRateLimiter & registerLimiter(const std::string &connector_name, const AdaptiveRateLimiterConfig &config={})`
- Source: `include/ingestion/adaptive_rate_limiter.h`:358
- Brief: Register a rate limiter for a connector.
- Parameters:
  - `connector_name` (const std::string &): Name of the connector.
  - `config` (const AdaptiveRateLimiterConfig &): Input parameter.
- Return: Reference to the newly created rate limiter
- Details: Register Limiter. connector_name Unique name of the connector config Rate limiting configuration Reference to the newly created rate limiter connector_name Name of the connector. config Input parameter. Return value. Calls: lock().

#### `bool unregisterLimiter(const std::string &connector_name)`
- Source: `include/ingestion/adaptive_rate_limiter.h`:377
- Brief: Unregister and remove a rate limiter.
- Parameters:
  - `connector_name` (const std::string &): Name of the connector.
- Return: true if the limiter was found and removed
- Details: Unregister Limiter. true if the limiter was found and removed connector_name Name of the connector. True when the operation succeeds. Calls: lock(), erase().

#### `~RateLimiterPool()=default`
- Source: `include/ingestion/adaptive_rate_limiter.h`:350
- Brief: n/a
- Parameters: none

### themis::ingestion::ReIngestionController

#### `ReIngestionController(std::shared_ptr<::themis::ingestion::WorkflowEngine > engine, std::shared_ptr< IngestionQualityJudge > judge)`
- Source: `include/ingestion/ingestion_quality_judge.h`:365
- Brief: Construct a controller.
- Parameters:
  - `engine` (std::shared_ptr<::themis::ingestion::WorkflowEngine >): Configured workflow engine (not null).
  - `judge` (std::shared_ptr< IngestionQualityJudge >): Quality judge to use for evaluation (not null).
- Details: engine Configured workflow engine (not null). judge Quality judge to use for evaluation (not null).

#### `void addObserver(std::shared_ptr< IIngestionQualityObserver > observer)`
- Source: `include/ingestion/ingestion_quality_judge.h`:399
- Brief: Add Observer.
- Parameters:
  - `observer` (std::shared_ptr< IIngestionQualityObserver >): Input parameter.
- Details: observer Input parameter.

#### `std::vector<::themis::ingestion::StepConfig > buildTargetedStepConfig(const IngestionQualityReport &report) const`
- Source: `include/ingestion/ingestion_quality_judge.h`:406
- Brief: Build a StepConfig override that focuses on the failing steps.
- Parameters:
  - `report` (const IngestionQualityReport &): n/a

#### `bool isImprovement(const IngestionQualityReport &a, const IngestionQualityReport &b) noexcept`
- Source: `include/ingestion/ingestion_quality_judge.h`:410
- Brief: Returns true when attempt b is a measurable improvement over a.
- Parameters:
  - `a` (const IngestionQualityReport &): n/a
  - `b` (const IngestionQualityReport &): n/a

#### `void notifyComplete(const std::string &doc_id, int attempt, bool improved) noexcept`
- Source: `include/ingestion/ingestion_quality_judge.h`:416
- Brief: n/a
- Parameters:
  - `doc_id` (const std::string &): n/a
  - `attempt` (int): n/a
  - `improved` (bool): n/a

#### `void notifyTriggered(const std::string &doc_id, int attempt, const std::vector< std::string > &reasons) noexcept`
- Source: `include/ingestion/ingestion_quality_judge.h`:413
- Brief: n/a
- Parameters:
  - `doc_id` (const std::string &): n/a
  - `attempt` (int): n/a
  - `reasons` (const std::vector< std::string > &): n/a

#### `RunResult process(const ::themis::ingestion::FileManifest &manifest)`
- Source: `include/ingestion/ingestion_quality_judge.h`:382
- Brief: Process a document through the quality-controlled ingestion loop.
- Parameters:
  - `manifest` (const ::themis::ingestion::FileManifest &): Input parameter.
- Return: RunResult with final quality report and extraction context.
- Details: ============================================================================ process() — the quality-controlled ingestion loop ============================================================================ Runs the workflow engine, evaluates quality, and re-ingests if needed. Stops when quality passes or IngestionJudgeConfig::max_reingestion_attempts is exhausted. manifest File manifest describing the document to ingest. RunResult with final quality report and extraction context. manifest Input parameter. Return value.

#### `void removeObserver(const IIngestionQualityObserver *observer)`
- Source: `include/ingestion/ingestion_quality_judge.h`:400
- Brief: Remove Observer.
- Parameters:
  - `observer` (const IIngestionQualityObserver *): Input parameter.
- Details: observer Input parameter.

#### `void setReIngestionProfile(const std::string &profile_name)`
- Source: `include/ingestion/ingestion_quality_judge.h`:395
- Brief: Override the workflow profile used for re-ingestion passes.
- Parameters:
  - `profile_name` (const std::string &): Name of the profile.
- Details: Set Re Ingestion Profile. When empty (the default), re-ingestion uses the same profile as the first pass. Set to a more thorough profile (e.g. "legal-thorough") to increase coverage during re-ingestion. profile_name Workflow profile name registered with the engine. profile_name Name of the profile.

#### `~ReIngestionController()`
- Source: `include/ingestion/ingestion_quality_judge.h`:368
- Brief: n/a
- Parameters: none

### themis::ingestion::ReferenceValidationReport

#### `ReferenceValidationReport()`
- Source: `include/ingestion/agentic_reference_validator.h`:94
- Brief: n/a
- Parameters: none

#### `bool hasNoDanglingRefs() const`
- Source: `include/ingestion/agentic_reference_validator.h`:97
- Brief: Returns true when there are no dangling (unresolved) references.
- Parameters: none

### themis::ingestion::ReferenceValidationResult

#### `ReferenceValidationResult()`
- Source: `include/ingestion/agentic_reference_validator.h`:78
- Brief: n/a
- Parameters: none

#### `ReferenceValidationResult(LegalReference ref, bool found_, double conf, std::string msg="")`
- Source: `include/ingestion/agentic_reference_validator.h`:79
- Brief: n/a
- Parameters:
  - `ref` (LegalReference): n/a
  - `found_` (bool): n/a
  - `conf` (double): n/a
  - `msg` (std::string): n/a

### themis::ingestion::ReindexDecision

#### `nlohmann::json to_json() const`
- Source: `include/ingestion/reindex_decision_engine.h`:142
- Brief: Convert to JSON for logging/audit trail.
- Parameters: none
- Return: JSON object with all ReindexDecision fields.
- Details: JSON object with all ReindexDecision fields.

### themis::ingestion::ReindexDecisionEngine

#### `ReindexDecision decide_reindex(const EmbeddingMetadata &old_metadata, const EmbeddingMetadata &new_metadata, const ChunkingMetadata &old_chunking, const ChunkingMetadata &new_chunking, const IndexSchema &old_schema, const IndexSchema &new_schema) const`
- Source: `include/ingestion/reindex_decision_engine.h`:194
- Brief: Determine if reindex is required.
- Parameters:
  - `old_metadata` (const EmbeddingMetadata &): Current index embedding metadata
  - `new_metadata` (const EmbeddingMetadata &): Proposed embedding model
  - `old_chunking` (const ChunkingMetadata &): Current chunking profile (optional for first 3 triggers)
  - `new_chunking` (const ChunkingMetadata &): Proposed chunking profile
  - `old_schema` (const IndexSchema &): Current index schema (optional)
  - `new_schema` (const IndexSchema &): Proposed index schema
- Return: ReindexDecision with result
- Details: Checks 4 trigger conditions in order: Embedding model ID change (e.g., 0.9 -> 1.0) Embedding dimensionality change (e.g., 384 -> 1024) Chunking profile change (e.g., chunk_size 256 -> 512) Index schema major version change (e.g., 1.x -> 2.0) old_metadata Current index embedding metadata new_metadata Proposed embedding model old_chunking Current chunking profile (optional for first 3 triggers) new_chunking Proposed chunking profile old_schema Current index schema (optional) new_schema Proposed index schema ReindexDecision with result This function returns immediately on first trigger match. If no triggers match, returns {false, "no_reindex_needed", 0.0, true}.

#### `ReindexDecision decide_reindex_chunking_only(const ChunkingMetadata &old_chunking, const ChunkingMetadata &new_chunking) const`
- Source: `include/ingestion/reindex_decision_engine.h`:225
- Brief: Simplified API for chunking-only reindex decision.
- Parameters:
  - `old_chunking` (const ChunkingMetadata &): Current chunking profile
  - `new_chunking` (const ChunkingMetadata &): Proposed chunking profile
- Return: ReindexDecision
- Details: Used when only chunking profile change is relevant. old_chunking Current chunking profile new_chunking Proposed chunking profile ReindexDecision

#### `ReindexDecision decide_reindex_embedding_only(const EmbeddingMetadata &old_metadata, const EmbeddingMetadata &new_metadata) const`
- Source: `include/ingestion/reindex_decision_engine.h`:212
- Brief: Simplified API for embedding-only reindex decision.
- Parameters:
  - `old_metadata` (const EmbeddingMetadata &): Current embedding metadata
  - `new_metadata` (const EmbeddingMetadata &): Proposed embedding metadata
- Return: ReindexDecision
- Details: Used when only embedding model/dimension change is relevant. Ignores chunking and schema for faster path. old_metadata Current embedding metadata new_metadata Proposed embedding metadata ReindexDecision

#### `ReindexDecision decide_reindex_schema_only(const IndexSchema &old_schema, const IndexSchema &new_schema) const`
- Source: `include/ingestion/reindex_decision_engine.h`:238
- Brief: Simplified API for schema-only reindex decision.
- Parameters:
  - `old_schema` (const IndexSchema &): Current index schema
  - `new_schema` (const IndexSchema &): Proposed index schema
- Return: ReindexDecision
- Details: Used when only schema version change is relevant. old_schema Current index schema new_schema Proposed index schema ReindexDecision

### themis::ingestion::RelationBuilder

#### `RelationBuilder(RelationBuilderConfig cfg={})`
- Source: `include/ingestion/entity_assembler.h`:174
- Brief: n/a
- Parameters:
  - `cfg` (RelationBuilderConfig): n/a

#### `void build(ExtractionContext &ctx) const`
- Source: `include/ingestion/entity_assembler.h`:183
- Brief: Derive and append relations to ctx.relations.
- Parameters:
  - `ctx` (ExtractionContext &): Extraction context to read entities from and append relations to.
- Details: Idempotent if called multiple times (duplicate edges are not added). ctx Extraction context to read entities from and append relations to.

#### `void buildCitesRelations(ExtractionContext &ctx) const`
- Source: `include/ingestion/entity_assembler.h`:190
- Brief: n/a
- Parameters:
  - `ctx` (ExtractionContext &): n/a

#### `void buildCoOccurrence(ExtractionContext &ctx) const`
- Source: `include/ingestion/entity_assembler.h`:192
- Brief: n/a
- Parameters:
  - `ctx` (ExtractionContext &): n/a

#### `void buildIssuedByRelations(ExtractionContext &ctx) const`
- Source: `include/ingestion/entity_assembler.h`:193
- Brief: n/a
- Parameters:
  - `ctx` (ExtractionContext &): n/a

#### `void buildPartOfRelations(ExtractionContext &ctx) const`
- Source: `include/ingestion/entity_assembler.h`:191
- Brief: n/a
- Parameters:
  - `ctx` (ExtractionContext &): n/a

#### `bool edgeExists(const std::vector< EntityRelation > &rels, const std::string &from, const std::string &to, RelationType rt)`
- Source: `include/ingestion/entity_assembler.h`:196
- Brief: Returns true when an identical edge already exists in ctx.relations.
- Parameters:
  - `rels` (const std::vector< EntityRelation > &): Input parameter.
  - `from` (const std::string &): Input parameter.
  - `to` (const std::string &): Input parameter.
  - `rt` (RelationType): Input parameter.
- Return: True when the operation succeeds.
- Details: static rels Input parameter. from Input parameter. to Input parameter. rt Input parameter. True when the operation succeeds. Implements edgeExists without additional internal calls.

#### `bool wantsType(const std::string &t) const`
- Source: `include/ingestion/entity_assembler.h`:188
- Brief: n/a
- Parameters:
  - `t` (const std::string &): n/a

### themis::ingestion::ResourceMonitor

#### `ResourceMonitor()=default`
- Source: `include/ingestion/resource_monitor.h`:176
- Brief: Construct a resource monitor with default thresholds.
- Parameters: none

#### `ResourceMonitor(const ResourceMonitor &)=delete`
- Source: `include/ingestion/resource_monitor.h`:181
- Brief: n/a
- Parameters:
  - `<unnamed>` (const ResourceMonitor &): n/a

#### `void alertExhaustion(const ResourceExhaustionAlert &alert)`
- Source: `include/ingestion/resource_monitor.h`:404
- Brief: n/a
- Parameters:
  - `alert` (const ResourceExhaustionAlert &): n/a

#### `std::size_t calculatePerNodeQuota(std::size_t cluster_wide_limit) const`
- Source: `include/ingestion/resource_monitor.h`:374
- Brief: Calculate per-node resource quota given a cluster-wide limit.
- Parameters:
  - `cluster_wide_limit` (std::size_t): Total limit across all nodes
- Return: Per-node quota (cluster_wide_limit / cluster_size)
- Details: Useful for distributing a global limit across cluster nodes to prevent starvation. Example: if cluster-wide limit is 1000 items and there are 5 nodes, per-node quota is 200 items. cluster_wide_limit Total limit across all nodes Per-node quota (cluster_wide_limit / cluster_size)

#### `std::map< std::string, std::size_t > getAllComponentMemory() const`
- Source: `include/ingestion/resource_monitor.h`:306
- Brief: Get memory usage for all registered components.
- Parameters: none
- Return: Map of component name -> memory bytes
- Details: Map of component name -> memory bytes

#### `std::optional< std::size_t > getComponentMemory(const std::string &component_name) const`
- Source: `include/ingestion/resource_monitor.h`:280
- Brief: Get the current memory usage for a component.
- Parameters:
  - `component_name` (const std::string &): Component identifier
- Return: Memory usage in bytes, or std::nullopt if component not found
- Details: component_name Component identifier Memory usage in bytes, or std::nullopt if component not found

#### `std::size_t getDistributedClusterSize() const`
- Source: `include/ingestion/resource_monitor.h`:357
- Brief: Get the distributed cluster size.
- Parameters: none

#### `double getMemoryExhaustionThreshold() const`
- Source: `include/ingestion/resource_monitor.h`:246
- Brief: Get the current memory exhaustion threshold.
- Parameters: none

#### `QualityCheckTimeoutConfig getQualityCheckTimeoutConfig() const`
- Source: `include/ingestion/resource_monitor.h`:333
- Brief: Get the current quality check timeout configuration.
- Parameters: none

#### `double getSystemMemoryPercent() const`
- Source: `include/ingestion/resource_monitor.h`:229
- Brief: Get current system memory usage as a percentage (0-100).
- Parameters: none
- Return: Percentage of total system memory currently in use
- Details: Percentage of total system memory currently in use

#### `std::size_t getTotalComponentMemory() const`
- Source: `include/ingestion/resource_monitor.h`:293
- Brief: Get total memory usage across all registered components.
- Parameters: none

#### `bool isMonitoring() const`
- Source: `include/ingestion/resource_monitor.h`:210
- Brief: Check if monitoring is active.
- Parameters: none

#### `void onResourceExhaustion(ResourceExhaustionCallback callback)`
- Source: `include/ingestion/resource_monitor.h`:218
- Brief: Register a callback to be invoked on resource exhaustion events.
- Parameters:
  - `callback` (ResourceExhaustionCallback): Function to invoke when a resource exhaustion event occurs
- Details: callback Function to invoke when a resource exhaustion event occurs

#### `ResourceMonitor & operator=(const ResourceMonitor &)=delete`
- Source: `include/ingestion/resource_monitor.h`:182
- Brief: n/a
- Parameters:
  - `<unnamed>` (const ResourceMonitor &): n/a

#### `void registerComponentMemory(const std::string &component_name, std::size_t memory_bytes)`
- Source: `include/ingestion/resource_monitor.h`:258
- Brief: Register a component and its initial memory usage.
- Parameters:
  - `component_name` (const std::string &): Logical name of the component (e.g., "api_connector")
  - `memory_bytes` (std::size_t): Initial memory allocation in bytes
- Details: component_name Logical name of the component (e.g., "api_connector") memory_bytes Initial memory allocation in bytes

#### `void setDistributedClusterSize(std::size_t node_count)`
- Source: `include/ingestion/resource_monitor.h`:349
- Brief: Notify the monitor of the current distributed cluster size.
- Parameters:
  - `node_count` (std::size_t): Number of nodes in the cluster
- Details: Used for coordinating resource limits across multiple nodes. For example, if cluster size is 3, each node's local limit might be adjusted to 1/3 of the cluster-wide limit. node_count Number of nodes in the cluster

#### `void setMemoryExhaustionThreshold(double percent_threshold)`
- Source: `include/ingestion/resource_monitor.h`:238
- Brief: Set the memory usage threshold that triggers exhaustion alerts.
- Parameters:
  - `percent_threshold` (double): Percentage (0-100) above which to alert
- Details: percent_threshold Percentage (0-100) above which to alert

#### `void setQualityCheckTimeoutConfig(const QualityCheckTimeoutConfig &config)`
- Source: `include/ingestion/resource_monitor.h`:324
- Brief: Set the quality check timeout configuration.
- Parameters:
  - `config` (const QualityCheckTimeoutConfig &): n/a

#### `void startMonitoring()`
- Source: `include/ingestion/resource_monitor.h`:192
- Brief: Start background monitoring thread.
- Parameters: none
- Details: The monitor thread polls system resources and checks component usage at a regular interval. Default interval: 100 ms.

#### `void stopMonitoring()`
- Source: `include/ingestion/resource_monitor.h`:203
- Brief: Stop background monitoring thread.
- Parameters: none

#### `void unregisterComponent(const std::string &component_name)`
- Source: `include/ingestion/resource_monitor.h`:314
- Brief: Remove a component from memory tracking.
- Parameters:
  - `component_name` (const std::string &): n/a

#### `void updateComponentMemory(const std::string &component_name, std::size_t memory_bytes)`
- Source: `include/ingestion/resource_monitor.h`:269
- Brief: Update the memory usage reported for a component.
- Parameters:
  - `component_name` (const std::string &): Component identifier
  - `memory_bytes` (std::size_t): Updated memory usage
- Details: component_name Component identifier memory_bytes Updated memory usage

#### `~ResourceMonitor()`
- Source: `include/ingestion/resource_monitor.h`:178
- Brief: n/a
- Parameters: none

### themis::ingestion::RetryConfig

#### `RetryConfig()=default`
- Source: `include/ingestion/ingestion_manager.h`:174
- Brief: n/a
- Parameters: none

### themis::ingestion::S3Connector

#### `S3Connector()`
- Source: `include/ingestion/s3_connector.h`:99
- Brief: n/a
- Parameters: none

#### `S3Connector(const S3Connector &)=delete`
- Source: `include/ingestion/s3_connector.h`:103
- Brief: n/a
- Parameters:
  - `<unnamed>` (const S3Connector &): n/a

#### `size_t getDocumentCount() const override`
- Source: `include/ingestion/s3_connector.h`:126
- Brief: Always returns 0 — object count requires a full bucket listing.
- Parameters: none

#### `IngestionStats ingest(const std::string &target_collection, ProgressCallback progress_callback) override`
- Source: `include/ingestion/s3_connector.h`:140
- Brief: List objects and ingest each one as a document.
- Parameters:
  - `target_collection` (const std::string &): Input parameter.
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: Ingest. Pagination uses ListObjectsV2 continuation tokens. Each listed object is downloaded (up to max_concurrent_downloads in parallel) and its content is extracted via FileSystemIngester's format readers (for .jsonl, .csv, .parquet, .json, .txt, etc.) or treated as raw text for unknown extensions. When THEMIS_ENABLE_S3 is not defined and no mock is injected, returns immediately with a CONNECTOR_NOT_SUPPORTED error. target_collection Input parameter. progress_callback Input parameter. Return value. Implements ingest without additional internal calls.

#### `bool initialize(const SourceConfig &config) override`
- Source: `include/ingestion/s3_connector.h`:113
- Brief: Initialize the connector from a source configuration.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: true on success
- Details: Initialize. config type must be SourceType::OBJECT_STORAGE. location is used as the bucket name unless options["bucket"] is set. true on success config Input parameter. True when the operation succeeds. Implements initialize without additional internal calls.

#### `bool isAvailable() const override`
- Source: `include/ingestion/s3_connector.h`:121
- Brief: Check whether the bucket is reachable.
- Parameters: none
- Details: With a mock injected, always returns true. Without a mock, requires THEMIS_ENABLE_S3 at build time and valid credentials.

#### `S3Connector & operator=(const S3Connector &)=delete`
- Source: `include/ingestion/s3_connector.h`:104
- Brief: n/a
- Parameters:
  - `<unnamed>` (const S3Connector &): n/a

#### `void setCheckpointStore(std::shared_ptr< CheckpointStore > store)`
- Source: `include/ingestion/s3_connector.h`:149
- Brief: Inject a CheckpointStore for incremental mode.
- Parameters:
  - `store` (std::shared_ptr< CheckpointStore >): Input parameter.
- Details: Set Checkpoint Store. When set, the connector reads the stored cursor on startup (used as StartAfter) and writes an updated cursor after each successful run. store Input parameter. Calls: std::move().

#### `void setDocumentWriteForTesting(DocumentWriteFn fn)`
- Source: `include/ingestion/s3_connector.h`:200
- Brief: Set Document Write For Testing.
- Parameters:
  - `fn` (DocumentWriteFn): Input parameter.
- Details: fn Input parameter. Calls: std::move().

#### `void setObjectFetchForTesting(ObjectFetchFn fetch_fn)`
- Source: `include/ingestion/s3_connector.h`:185
- Brief: Set Object Fetch For Testing.
- Parameters:
  - `fetch_fn` (ObjectFetchFn): n/a
- Details: fn Input parameter. Calls: setObjectFetchProvider(), std::move().

#### `void setObjectFetchProvider(ObjectFetchFn fetch_fn)`
- Source: `include/ingestion/s3_connector.h`:183
- Brief: Set Object Fetch Provider.
- Parameters:
  - `fetch_fn` (ObjectFetchFn): n/a
- Details: fn Input parameter. Calls: setObjectFetchForTesting(), std::move().

#### `void setObjectListForTesting(ObjectListFn list_fn)`
- Source: `include/ingestion/s3_connector.h`:184
- Brief: Set Object List For Testing.
- Parameters:
  - `list_fn` (ObjectListFn): n/a
- Details: fn Input parameter. Calls: setObjectListProvider(), std::move().

#### `void setObjectListProvider(ObjectListFn list_fn)`
- Source: `include/ingestion/s3_connector.h`:182
- Brief: Inject mock listing/fetch functions (replaces all AWS SDK calls).
- Parameters:
  - `list_fn` (ObjectListFn): n/a
- Details: Set Object List Provider. Pass empty functors to restore the real provider path. fn Input parameter. Calls: setObjectListForTesting(), std::move().

#### `void setRetryConfig(const RetryConfig &config)`
- Source: `include/ingestion/s3_connector.h`:154
- Brief: Configure retry behaviour.
- Parameters:
  - `config` (const RetryConfig &): Input parameter.
- Details: Set Retry Config. config Input parameter. Implements setRetryConfig without additional internal calls.

#### `~S3Connector() override`
- Source: `include/ingestion/s3_connector.h`:100
- Brief: n/a
- Parameters: none

### themis::ingestion::S3Connector::Impl

#### `Impl()=default`
- Source: `src/ingestion/s3_connector.cpp`:265
- Brief: n/a
- Parameters: none

#### `std::string extractText(const std::string &key, const std::string &body, const fs::path &tmp_dir)`
- Source: `src/ingestion/s3_connector.cpp`:487
- Brief: Extract Text.
- Parameters:
  - `key` (const std::string &): Input parameter.
  - `body` (const std::string &): Input parameter.
  - `tmp_dir` (const fs::path &): Input parameter.
- Return: Return value.
- Details: key Input parameter. body Input parameter. tmp_dir Input parameter. Return value. Calls: s3KeyExtension(), isFlatFileExtension(), extractViaFileSystemIngester(), empty(), s3JsonExtractField().

#### `void finaliseStats(IngestionStats &stats, const std::chrono::steady_clock::time_point &start) const`
- Source: `src/ingestion/s3_connector.cpp`:789
- Brief: n/a
- Parameters:
  - `stats` (IngestionStats &): n/a
  - `start` (const std::chrono::steady_clock::time_point &): n/a

#### `size_t getDocumentCount() const`
- Source: `src/ingestion/s3_connector.cpp`:337
- Brief: n/a
- Parameters: none

#### `IngestionStats ingest(const std::string &target_collection, ProgressCallback progress_callback)`
- Source: `src/ingestion/s3_connector.cpp`:346
- Brief: Ingest.
- Parameters:
  - `target_collection` (const std::string &): Input parameter.
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: target_collection Input parameter. progress_callback Input parameter. Return value. Calls: std::chrono::steady_clock::now(), empty(), addError(), finaliseStats(), read(), makeTmpDir(), fs::create_directories(), ingestFromMock().

#### `void ingestFromMock(IngestionStats &stats, ProgressCallback &progress_callback, const std::string &start_after, const fs::path &tmp_dir)`
- Source: `src/ingestion/s3_connector.cpp`:601
- Brief: Ingest From Mock.
- Parameters:
  - `stats` (IngestionStats &): Input/output parameter.
  - `progress_callback` (ProgressCallback &): Input/output parameter.
  - `start_after` (const std::string &): Input parameter.
  - `tmp_dir` (const fs::path &): Input parameter.
- Details: stats Input/output parameter. progress_callback Input/output parameter. start_after Input parameter. tmp_dir Input parameter. Calls: list_fn_(), empty(), reserve(), size(), isS3KeySafe(), addError(), push_back(), processBatch().

#### `bool initialize(const SourceConfig &config)`
- Source: `src/ingestion/s3_connector.cpp`:274
- Brief: Initialize.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: True when the operation succeeds.
- Details: config Input parameter. True when the operation succeeds. Calls: find(), end(), opt(), std::stoull(), max(), empty().

#### `bool isAvailable() const`
- Source: `src/ingestion/s3_connector.cpp`:325
- Brief: n/a
- Parameters: none

#### `void processBatch(const std::vector< std::string > &keys, IngestionStats &stats, ProgressCallback &progress_callback, const fs::path &tmp_dir, std::function< std::string(const std::string &)> fetcher)`
- Source: `src/ingestion/s3_connector.cpp`:516
- Brief: n/a
- Parameters:
  - `keys` (const std::vector< std::string > &): n/a
  - `stats` (IngestionStats &): n/a
  - `progress_callback` (ProgressCallback &): n/a
  - `tmp_dir` (const fs::path &): n/a
  - `fetcher` (std::function< std::string(const std::string &)>): n/a

#### `void setCheckpointStore(std::shared_ptr< CheckpointStore > store)`
- Source: `src/ingestion/s3_connector.cpp`:445
- Brief: Set Checkpoint Store.
- Parameters:
  - `store` (std::shared_ptr< CheckpointStore >): Input parameter.
- Details: store Input parameter. Calls: std::move().

#### `void setDocumentWriteForTesting(S3Connector::DocumentWriteFn fn)`
- Source: `src/ingestion/s3_connector.cpp`:473
- Brief: Set Document Write For Testing.
- Parameters:
  - `fn` (S3Connector::DocumentWriteFn): Input parameter.
- Details: fn Input parameter. Calls: std::move().

#### `void setObjectFetchForTesting(ObjectFetchFn fn)`
- Source: `src/ingestion/s3_connector.cpp`:467
- Brief: Set Object Fetch For Testing.
- Parameters:
  - `fn` (ObjectFetchFn): Input parameter.
- Details: fn Input parameter. Calls: std::move().

#### `void setObjectListForTesting(ObjectListFn fn)`
- Source: `src/ingestion/s3_connector.cpp`:461
- Brief: Set Object List For Testing.
- Parameters:
  - `fn` (ObjectListFn): Input parameter.
- Details: fn Input parameter. Calls: std::move().

#### `void setRetryConfig(const RetryConfig &c)`
- Source: `src/ingestion/s3_connector.cpp`:454
- Brief: Set Retry Config.
- Parameters:
  - `c` (const RetryConfig &): Input parameter.
- Details: c Input parameter. Implements setRetryConfig without additional internal calls.

#### `~Impl()=default`
- Source: `src/ingestion/s3_connector.cpp`:266
- Brief: n/a
- Parameters: none

### themis::ingestion::SchemaConfig

#### `SchemaConfig()=default`
- Source: `include/ingestion/ingestion_manager.h`:338
- Brief: n/a
- Parameters: none

#### `bool isEnabled() const`
- Source: `include/ingestion/ingestion_manager.h`:341
- Brief: Returns true when at least one validation rule is set.
- Parameters: none

### themis::ingestion::SchemaFieldRule

#### `SchemaFieldRule()=default`
- Source: `include/ingestion/ingestion_manager.h`:301
- Brief: n/a
- Parameters: none

### themis::ingestion::SemanticValidationResult

#### `SemanticValidationResult()=default`
- Source: `include/ingestion/semantic_validator.h`:121
- Brief: n/a
- Parameters: none

#### `std::vector< QualityGateResult > failedGates() const`
- Source: `include/ingestion/semantic_validator.h`:124
- Brief: Return only the gates that failed.
- Parameters: none

#### `std::vector< QualityGateResult > passedGates() const`
- Source: `include/ingestion/semantic_validator.h`:136
- Brief: Return only the gates that passed.
- Parameters: none

### themis::ingestion::SemanticValidator

#### `SemanticValidator()`
- Source: `include/ingestion/semantic_validator.h`:222
- Brief: n/a
- Parameters: none

#### `double computeScore(const DeonticExtraction &extraction, const std::string &text)`
- Source: `include/ingestion/semantic_validator.h`:299
- Brief: Compute a composite score from extraction results.
- Parameters:
  - `extraction` (const DeonticExtraction &): n/a
  - `text` (const std::string &): n/a

#### `LegalExtractionResult extractDocument(const std::string &document_id, const std::string &full_text) const`
- Source: `include/ingestion/semantic_validator.h`:244
- Brief: Build a LegalExtractionResult for a complete document.
- Parameters:
  - `document_id` (const std::string &): Identifier for the document (e.g. "BImSchG_2024")
  - `full_text` (const std::string &): Complete text of the legal document
- Return: Aggregated LegalExtractionResult
- Details: Splits the document into provisions (by § pattern), runs extraction and validation on each, and returns an aggregated result. document_id Identifier for the document (e.g. "BImSchG_2024") full_text Complete text of the legal document Aggregated LegalExtractionResult

#### `bool hasSection(const std::string &text)`
- Source: `include/ingestion/semantic_validator.h`:293
- Brief: Check the section-hierarchy gate: does the text contain a § pattern?
- Parameters:
  - `text` (const std::string &): n/a

#### `bool hasTemporal(const std::string &text)`
- Source: `include/ingestion/semantic_validator.h`:296
- Brief: Check the temporal-present gate: does the text contain a date pattern?
- Parameters:
  - `text` (const std::string &): n/a

#### `void setExtractor(DeonticExtractor extractor)`
- Source: `include/ingestion/semantic_validator.h`:286
- Brief: Replace the internal DeonticExtractor with a pre-configured one.
- Parameters:
  - `extractor` (DeonticExtractor): Input parameter.
- Details: Set Extractor. SoC / DIP noteThe default extractor uses built-in regex rules. To activate an LLM-backed extractor, build one via LegalLlmAdapter::buildExtractor() and inject it here. The SemanticValidator remains entirely free of any llm/ or LegalLlmAdapter knowledge — the caller provides the pre-built extractor. Example: //Inwiringcode(notiningestion/): LegalLlmAdapteradapter(bridge); DeonticExtractorllm_extractor=adapter.buildExtractor(0.75); SemanticValidatorvalidator; validator.setExtractor(std::move(llm_extractor)); extractor Pre-configured DeonticExtractor (moved in). extractor Input parameter. Calls: std::move().

#### `void setQualityGates(const LegalQualityGates &gates)`
- Source: `include/ingestion/semantic_validator.h`:252
- Brief: Configure the quality gates to apply.
- Parameters:
  - `gates` (const LegalQualityGates &): Input parameter.
- Details: Set Quality Gates. gates Quality gate configuration struct gates Input parameter. Implements setQualityGates without additional internal calls.

#### `void setValidatorFn(ValidatorFn fn)`
- Source: `include/ingestion/semantic_validator.h`:261
- Brief: Replace the built-in validation logic with a custom function.
- Parameters:
  - `fn` (ValidatorFn): Input parameter.
- Details: Set Validator Fn. Pass an empty ValidatorFn{} to restore the built-in logic. fn Custom validation function, or empty to reset fn Input parameter. Calls: std::move().

#### `SemanticValidationResult validate(const DeonticExtraction &extraction, const std::string &text) const`
- Source: `include/ingestion/semantic_validator.h`:231
- Brief: Validate a deontic extraction result against the configured gates.
- Parameters:
  - `extraction` (const DeonticExtraction &): Result from DeonticExtractor::extract()
  - `text` (const std::string &): Original document text (used for pattern checks)
- Return: SemanticValidationResult with gate details and score
- Details: extraction Result from DeonticExtractor::extract() text Original document text (used for pattern checks) SemanticValidationResult with gate details and score

#### `SemanticValidationResult validateBuiltin(const DeonticExtraction &extraction, const std::string &text) const`
- Source: `include/ingestion/semantic_validator.h`:289
- Brief: n/a
- Parameters:
  - `extraction` (const DeonticExtraction &): n/a
  - `text` (const std::string &): n/a

### themis::ingestion::SourcePreview

#### `SourcePreview()=default`
- Source: `include/ingestion/ingestion_manager.h`:205
- Brief: n/a
- Parameters: none

### themis::ingestion::SourceStatus

#### `SourceStatus()=default`
- Source: `include/ingestion/ingestion_manager.h`:1937
- Brief: n/a
- Parameters: none

### themis::ingestion::StepConfig

#### `bool quarantineOnFailure() const`
- Source: `include/ingestion/ingestion_step.h`:59
- Brief: Returns true when on_failure == "quarantine".
- Parameters: none

#### `bool skipOnFailure() const`
- Source: `include/ingestion/ingestion_step.h`:57
- Brief: Returns true when on_failure == "skip".
- Parameters: none

### themis::ingestion::StepRegistry

#### `StepRegistry()`
- Source: `include/ingestion/workflow_engine.h`:130
- Brief: n/a
- Parameters: none

#### `StepRegistry(const StepRegistry &)=delete`
- Source: `include/ingestion/workflow_engine.h`:134
- Brief: n/a
- Parameters:
  - `<unnamed>` (const StepRegistry &): n/a

#### `std::shared_ptr< IIngestionStep > getStep(const std::string &plugin_name) const`
- Source: `include/ingestion/workflow_engine.h`:170
- Brief: Retrieve a registered step by name.
- Parameters:
  - `plugin_name` (const std::string &): n/a
- Return: Shared pointer or nullptr when not found.
- Details: Shared pointer or nullptr when not found.

#### `bool hasStep(const std::string &plugin_name) const`
- Source: `include/ingestion/workflow_engine.h`:175
- Brief: Returns true when a step with the given name is registered.
- Parameters:
  - `plugin_name` (const std::string &): n/a

#### `std::vector< std::string > listSteps() const`
- Source: `include/ingestion/workflow_engine.h`:180
- Brief: List all registered step names.
- Parameters: none

#### `Result< void > loadStepPlugin(const std::string &plugin_name, const std::string &library_path, const StepPluginManifest &manifest={})`
- Source: `include/ingestion/workflow_engine.h`:161
- Brief: Load a dynamic step plugin from a shared library.
- Parameters:
  - `plugin_name` (const std::string &): Name of the plugin.
  - `library_path` (const std::string &): Path to the library.
  - `manifest` (const StepPluginManifest &): Input parameter.
- Return: Error when the library cannot be loaded, the entry point is missing, or sandbox validation fails.
- Details: Load Step Plugin. Calls themis_create_step() from the .so/.dll. If manifest is provided, the library path and MIME type are validated before dlopen() (§Phase 3 DLL sandbox). plugin_name Logical name to register the plugin under. library_path Absolute filesystem path to the shared library. manifest Optional sandbox constraints. Empty manifest (default) permits any path and MIME type. Error when the library cannot be loaded, the entry point is missing, or sandbox validation fails. plugin_name Name of the plugin. library_path Path to the library. manifest Input parameter. Return value. Calls: empty(), fs::weakly_canonical(), string(), rfind(), tl::make_unexpected(), sf(), is_open(), json::parse().

#### `StepRegistry & operator=(const StepRegistry &)=delete`
- Source: `include/ingestion/workflow_engine.h`:135
- Brief: n/a
- Parameters:
  - `<unnamed>` (const StepRegistry &): n/a

#### `Result< void > registerStep(const std::string &plugin_name, std::shared_ptr< IIngestionStep > step)`
- Source: `include/ingestion/workflow_engine.h`:144
- Brief: Register a pre-built step instance.
- Parameters:
  - `plugin_name` (const std::string &): Name of the plugin.
  - `step` (std::shared_ptr< IIngestionStep >): Input parameter.
- Return: Error if a step with that name is already registered.
- Details: Register Step. plugin_name Fully qualified name (e.g. "builtin.parse_text") step Shared pointer to the step implementation. Error if a step with that name is already registered. plugin_name Name of the plugin. step Input parameter. Return value. Calls: empty(), tl::make_unexpected(), lock(), count(), std::move().

#### `Result< void > unloadStep(const std::string &plugin_name)`
- Source: `include/ingestion/workflow_engine.h`:188
- Brief: Unload and remove a step from the registry.
- Parameters:
  - `plugin_name` (const std::string &): Name of the plugin.
- Return: Return value.
- Details: Unload Step. For dynamically loaded plugins this also calls themis_destroy_step() and closes the library handle. plugin_name Name of the plugin. Return value. Calls: lock(), find(), end(), tl::make_unexpected(), closeDynamicLibrary(), erase().

#### `~StepRegistry()`
- Source: `include/ingestion/workflow_engine.h`:131
- Brief: n/a
- Parameters: none

### themis::ingestion::TemporalExtractor

#### `TemporalExtractor()=default`
- Source: `include/ingestion/legal_domain.h`:139
- Brief: n/a
- Parameters: none

#### `TemporalValidity extract(const std::string &text) const`
- Source: `include/ingestion/legal_domain.h`:147
- Brief: Extract temporal validity from free text.
- Parameters:
  - `text` (const std::string &): Document or section text.
- Return: Validity; both fields nullopt if nothing found.
- Details: text Document or section text. Validity; both fields nullopt if nothing found.

#### `TemporalValidity merge(const TemporalValidity &text_validity, const nlohmann::json &metadata) const`
- Source: `include/ingestion/legal_domain.h`:157
- Brief: Merge text-derived validity with metadata hints.
- Parameters:
  - `text_validity` (const TemporalValidity &): Result from extract(text).
  - `metadata` (const nlohmann::json &): JSON metadata object (may carry "effective_from", "effective_to", "date", "Inkrafttreten" keys).
- Return: Merged result; metadata takes precedence.
- Details: text_validity Result from extract(text). metadata JSON metadata object (may carry "effective_from", "effective_to", "date", "Inkrafttreten" keys). Merged result; metadata takes precedence.

#### `std::string normaliseDate(const std::string &raw)`
- Source: `include/ingestion/legal_domain.h`:166
- Brief: Normalise a German date string to ISO 8601 ("YYYY-MM-DD").
- Parameters:
  - `raw` (const std::string &): Input parameter.
- Return: Return value.
- Details: Normalise Date. Handles DD.MM.YYYY and German month names; returns input unchanged on parse failure. raw Input parameter. Return value. Calls: themis::utils::trim(), re_dmy(), std::regex_search(), str(), pad2(), re_gm(), parseGermanMonth(), empty().

### themis::ingestion::TestItem

#### `TestItem(TestItem &&other)=default`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:57
- Brief: n/a
- Parameters:
  - `other` (TestItem &&): n/a

#### `TestItem(const TestItem &other)=default`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:55
- Brief: n/a
- Parameters:
  - `other` (const TestItem &): n/a

#### `TestItem(int id=0, const std::string &d="", std::size_t payload_size=0)`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:51
- Brief: n/a
- Parameters:
  - `id` (int): n/a
  - `d` (const std::string &): n/a
  - `payload_size` (std::size_t): n/a

#### `TestItem & operator=(TestItem &&other)=default`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:58
- Brief: n/a
- Parameters:
  - `other` (TestItem &&): n/a

#### `TestItem & operator=(const TestItem &other)=default`
- Source: `tests/ingestion/test_ingestion_queue_saturation_stress.cpp`:56
- Brief: n/a
- Parameters:
  - `other` (const TestItem &): n/a

### themis::ingestion::TokenBucket

#### `TokenBucket(double requests_per_second)`
- Source: `src/ingestion/ingestion_manager.cpp`:559
- Brief: Token Bucket.
- Parameters:
  - `requests_per_second` (double): Input parameter.
- Return: Return value.
- Details: requests_per_second Input parameter. Return value.

#### `void consume()`
- Source: `src/ingestion/ingestion_manager.cpp`:568
- Brief: Consume.
- Parameters: none
- Details: Calls: lock(), refill(), unlock(), std::this_thread::sleep_for().

#### `bool isEnabled() const`
- Source: `src/ingestion/ingestion_manager.cpp`:586
- Brief: n/a
- Parameters: none

#### `void refill()`
- Source: `src/ingestion/ingestion_manager.cpp`:593
- Brief: Refill.
- Parameters: none
- Details: Calls: std::chrono::steady_clock::now(), count(), std::min().

### themis::ingestion::VectorIndexSinkAdapter

#### `VectorIndexSinkAdapter(std::shared_ptr< themis::VectorIndexManager > vector_index, std::shared_ptr< themis::SecondaryIndexManager > source_index, std::string object_name, std::size_t dimension, std::string vector_field="embedding")`
- Source: `include/ingestion/ingestion_sinks.h`:458
- Brief: Create a persistent vector sink with authoritative source materialization.
- Parameters:
  - `vector_index` (std::shared_ptr< themis::VectorIndexManager >): RocksDB-backed index; must be non-null.
  - `source_index` (std::shared_ptr< themis::SecondaryIndexManager >): Secondary index manager sharing the retrieval storage; must be non-null and is used to persist source text records.
  - `object_name` (std::string): Namespace that must match an already initialized index, or is used to initialize an empty index.
  - `dimension` (std::size_t): Positive embedding dimension.
  - `vector_field` (std::string): Indexed entity field containing the embedding.
- Throws:
  - std::invalid_argument: for null indexes, an empty namespace, or zero dimension.
- Details: vector_index RocksDB-backed index; must be non-null. source_index Secondary index manager sharing the retrieval storage; must be non-null and is used to persist source text records. object_name Namespace that must match an already initialized index, or is used to initialize an empty index. dimension Positive embedding dimension. vector_field Indexed entity field containing the embedding. std::invalid_argument for null indexes, an empty namespace, or zero dimension. Writes the vector entity before its source row so an ownership-guard rejection cannot replace an existing source record. A source-row failure is returned after the vector has committed; the operations are not atomic. RAG materialization rejects missing or mismatched source rows, but other vector consumers do not inherit that check.

#### `Result< void > ensureInitialized() const`
- Source: `include/ingestion/ingestion_sinks.h`:490
- Brief: n/a
- Parameters: none

#### `const VectorRecord * findByChunkId(const std::string &chunk_id) const override`
- Source: `include/ingestion/ingestion_sinks.h`:487
- Brief: Return a vector committed by this adapter.
- Parameters:
  - `chunk_id` (const std::string &): Exact logical primary key.
- Return: Borrowed record, or nullptr if this adapter has not persisted it.
- Details: chunk_id Exact logical primary key. Borrowed record, or nullptr if this adapter has not persisted it. The record remains visible if the later source-row write fails; inspect writeVectors()'s result to determine source materialization.

#### `std::size_t vectorCount() const override`
- Source: `include/ingestion/ingestion_sinks.h`:479
- Brief: Returns the vector manager's current count.
- Parameters: none
- Return: Number of vectors represented by the manager.
- Throws:
  - std::runtime_error: if its cache is inconsistent.
- Details: Number of vectors represented by the manager. std::runtime_error if its cache is inconsistent.

#### `Result< void > writeVectors(const std::vector< VectorRecord > &records, const VectorWriteContext &context) override`
- Source: `include/ingestion/ingestion_sinks.h`:474
- Brief: Persist vector records with their trusted operation owner.
- Parameters:
  - `records` (const std::vector< VectorRecord > &): Input parameter.
  - `context` (const VectorWriteContext &): Required authoritative tenant and target collection.
- Return: Error if ownership, record data, source persistence, or vector manager persistence fails. Missing/invalid ownership is rejected before any source or vector write.
- Details: Write Vectors. records Records to write; each logical PK is the entity's actual PK. context Required authoritative tenant and target collection. Error if ownership, record data, source persistence, or vector manager persistence fails. Missing/invalid ownership is rejected before any source or vector write. TVOWN v1 is stored in the same serialized entity as the embedding; this does not enable collection-scoped candidate generation. records Input parameter. Return value. Calls: ensureInitialized(), lock(), size(), tl::make_unexpected(), Error(), addEntity(), toVectorEntity().

### themis::ingestion::WebCrawlerConnector

#### `WebCrawlerConnector()`
- Source: `include/ingestion/web_crawler_connector.h`:82
- Brief: n/a
- Parameters: none

#### `WebCrawlerConnector(const WebCrawlerConnector &)=delete`
- Source: `include/ingestion/web_crawler_connector.h`:86
- Brief: n/a
- Parameters:
  - `<unnamed>` (const WebCrawlerConnector &): n/a

#### `size_t getDocumentCount() const override`
- Source: `include/ingestion/web_crawler_connector.h`:107
- Brief: Returns 0 – the total page count is not known before crawling.
- Parameters: none

#### `IngestionStats ingest(const std::string &target_collection, ProgressCallback progress_callback) override`
- Source: `include/ingestion/web_crawler_connector.h`:116
- Brief: Crawl pages starting from the seed URL and ingest their content.
- Parameters:
  - `target_collection` (const std::string &): Input parameter.
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: Ingest. Performs breadth-first crawling up to max_depth levels and max_pages total pages. Each page's text content is extracted and accumulated in the returned statistics. target_collection Input parameter. progress_callback Input parameter. Return value. Implements ingest without additional internal calls.

#### `bool initialize(const SourceConfig &config) override`
- Source: `include/ingestion/web_crawler_connector.h`:95
- Brief: Initialize the connector from a source configuration.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: true on success
- Details: Initialize. config Must have type == SourceType::WEB_CRAWLER; location is the seed URL or sitemap URL. true on success config Input parameter. True when the operation succeeds. Implements initialize without additional internal calls.

#### `bool isAvailable() const override`
- Source: `include/ingestion/web_crawler_connector.h`:102
- Brief: Check whether the seed URL is reachable (HTTP 2xx response).
- Parameters: none
- Details: Returns false when the seed URL is empty or malformed.

#### `WebCrawlerConnector & operator=(const WebCrawlerConnector &)=delete`
- Source: `include/ingestion/web_crawler_connector.h`:87
- Brief: n/a
- Parameters:
  - `<unnamed>` (const WebCrawlerConnector &): n/a

#### `void setHttpFetchForTesting(HttpFetchFn fn)`
- Source: `include/ingestion/web_crawler_connector.h`:140
- Brief: Inject a mock HTTP fetch function (unit testing only).
- Parameters:
  - `fn` (HttpFetchFn): Input parameter.
- Details: Set Http Fetch For Testing. When set, every HTTP GET that would normally be performed via libcurl is replaced by a call to fn. Pass an empty HttpFetchFn{} to restore the real libcurl implementation. fn Input parameter. Calls: std::move().

#### `void setRetryConfig(const RetryConfig &config)`
- Source: `include/ingestion/web_crawler_connector.h`:122
- Brief: Configure retry behaviour for this connector.
- Parameters:
  - `config` (const RetryConfig &): Input parameter.
- Details: Set Retry Config. config Input parameter. Implements setRetryConfig without additional internal calls.

#### `~WebCrawlerConnector() override`
- Source: `include/ingestion/web_crawler_connector.h`:83
- Brief: n/a
- Parameters: none

### themis::ingestion::WebCrawlerConnector::Impl

#### `Impl()=default`
- Source: `src/ingestion/web_crawler_connector.cpp`:443
- Brief: n/a
- Parameters: none

#### `std::pair< int, std::string > fetchUrl(const std::string &url) const`
- Source: `src/ingestion/web_crawler_connector.cpp`:687
- Brief: n/a
- Parameters:
  - `url` (const std::string &): n/a

#### `size_t getDocumentCount() const`
- Source: `src/ingestion/web_crawler_connector.cpp`:493
- Brief: n/a
- Parameters: none

#### `IngestionStats ingest(const std::string &, ProgressCallback progress_callback)`
- Source: `src/ingestion/web_crawler_connector.cpp`:504
- Brief: Ingest.
- Parameters:
  - `<unnamed>` (const std::string &): n/a
  - `progress_callback` (ProgressCallback): Input parameter.
- Return: Return value.
- Details: param Input parameter. progress_callback Input parameter. Return value. Calls: addError(), urlOrigin(), empty(), fetchUrl(), parseRobotsTxt(), normaliseUrl(), count(), isDisallowedByRobots().

#### `bool initialize(const SourceConfig &config)`
- Source: `src/ingestion/web_crawler_connector.cpp`:451
- Brief: Initialize.
- Parameters:
  - `config` (const SourceConfig &): Input parameter.
- Return: True when the operation succeeds.
- Details: config Input parameter. True when the operation succeeds. Calls: empty(), isAllowedScheme(), find(), end(), std::stoi(), opt(), std::stoul().

#### `bool isAvailable() const`
- Source: `src/ingestion/web_crawler_connector.cpp`:484
- Brief: n/a
- Parameters: none

#### `void setHttpFetchForTesting(WebCrawlerConnector::HttpFetchFn fn)`
- Source: `src/ingestion/web_crawler_connector.cpp`:682
- Brief: Set Http Fetch For Testing.
- Parameters:
  - `fn` (WebCrawlerConnector::HttpFetchFn): Input parameter.
- Details: fn Input parameter. Calls: std::move().

#### `void setRetryConfig(const RetryConfig &config)`
- Source: `src/ingestion/web_crawler_connector.cpp`:673
- Brief: Set Retry Config.
- Parameters:
  - `config` (const RetryConfig &): Input parameter.
- Details: config Input parameter. Implements setRetryConfig without additional internal calls.

### themis::ingestion::WorkStealingPool

#### `WorkStealingPool(std::vector< std::shared_ptr< IIngestionWorkerNode > > nodes, std::string target_collection, std::chrono::seconds worker_timeout)`
- Source: `include/ingestion/ingestion_coordinator.h`:388
- Brief: Construct a work-stealing pool.
- Parameters:
  - `nodes` (std::vector< std::shared_ptr< IIngestionWorkerNode > >): Worker nodes (one thread per node).
  - `target_collection` (std::string): Collection written to by each worker.
  - `worker_timeout` (std::chrono::seconds): Per-source time limit (0 = disabled).
- Details: nodes Worker nodes (one thread per node). target_collection Collection written to by each worker. worker_timeout Per-source time limit (0 = disabled).

#### `size_t nodeCount() const`
- Source: `include/ingestion/ingestion_coordinator.h`:404
- Brief: n/a
- Parameters: none
- Return: Number of nodes (and threads) in the pool.
- Details: Number of nodes (and threads) in the pool.

#### `size_t pendingCount() const`
- Source: `include/ingestion/ingestion_coordinator.h`:407
- Brief: n/a
- Parameters: none
- Return: Total sources currently queued across all workers.
- Details: Total sources currently queued across all workers.

#### `std::vector< IngestionReport > run(ProgressCallback cb)`
- Source: `include/ingestion/ingestion_coordinator.h`:421
- Brief: Execute all queued sources with work stealing.
- Parameters:
  - `cb` (ProgressCallback): Input parameter.
- Return: One IngestionReport per processed source (order unspecified).
- Details: Run. Spawns one thread per worker node. Each thread processes sources from its own deque first; when empty it steals from the back of another worker's deque. Threads exit when no sources remain in any deque. cb Optional progress callback forwarded to each worker. One IngestionReport per processed source (order unspecified). cb Input parameter. Return value. Calls: empty(), load(), reserve(), size(), emplace_back(), joinable(), join(), lock().

#### `void submitTo(size_t worker_idx, SourceConfig source)`
- Source: `include/ingestion/ingestion_coordinator.h`:401
- Brief: Queue a source for a specific worker's initial deque.
- Parameters:
  - `worker_idx` (size_t): Input parameter.
  - `source` (SourceConfig): Input parameter.
- Details: Submit To. Must be called before run(). worker_idx Index into the node list (must be < nodeCount()). source Source to enqueue. worker_idx Input parameter. source Input parameter. Calls: assert(), size(), lock(), push_back(), std::move(), fetch_add().

#### `bool tryPopOwn(size_t idx, SourceConfig &out)`
- Source: `include/ingestion/ingestion_coordinator.h`:446
- Brief: Pop a source from this worker's own deque (front).
- Parameters:
  - `idx` (size_t): Input parameter.
  - `out` (SourceConfig &): Input/output parameter.
- Return: True when the operation succeeds.
- Details: Try Pop Own. idx Input parameter. out Input/output parameter. True when the operation succeeds. Calls: lock(), empty(), std::move(), front(), pop_front().

#### `bool trySteal(size_t thief_idx, SourceConfig &out)`
- Source: `include/ingestion/ingestion_coordinator.h`:449
- Brief: Steal a source from another worker's deque (back).
- Parameters:
  - `thief_idx` (size_t): Input parameter.
  - `out` (SourceConfig &): Input/output parameter.
- Return: True when the operation succeeds.
- Details: Try Steal. thief_idx Input parameter. out Input/output parameter. True when the operation succeeds. Calls: size(), lock(), empty(), std::move(), back(), pop_back().

#### `void workerFn(size_t my_idx, ProgressCallback cb)`
- Source: `include/ingestion/ingestion_coordinator.h`:443
- Brief: Worker thread body.
- Parameters:
  - `my_idx` (size_t): Input parameter.
  - `cb` (ProgressCallback): Input parameter.
- Details: Worker Fn. my_idx Input parameter. cb Input parameter. Calls: tryPopOwn(), trySteal(), load(), std::this_thread::yield(), fetch_sub(), ingest(), lock(), push_back().

### themis::ingestion::WorkflowEngine

#### `WorkflowEngine()`
- Source: `include/ingestion/workflow_engine.h`:243
- Brief: n/a
- Parameters: none

#### `WorkflowEngine(const WorkflowEngine &)=delete`
- Source: `include/ingestion/workflow_engine.h`:247
- Brief: n/a
- Parameters:
  - `<unnamed>` (const WorkflowEngine &): n/a

#### `Result< BaseEntitySet > execute(ExtractionContext &ctx)`
- Source: `include/ingestion/workflow_engine.h`:309
- Brief: Run the workflow against an already-constructed ExtractionContext.
- Parameters:
  - `ctx` (ExtractionContext &): Input/output parameter.
- Return: Assembled BaseEntitySet on success, or an error.
- Details: Execute. The engine selects a profile based on ctx.manifest.detected_mime and ctx.manifest.filename_stem + ctx.manifest.extension, then executes each step in order. ctx Pipeline context carrying the FileManifest. Modified in-place by each executed step. Assembled BaseEntitySet on success, or an error. ctx Input/output parameter. Return value. Calls: selectProfile(), tl::make_unexpected(), runProfile().

#### `Result< BaseEntitySet > executeWithProfile(const std::string &profile_name, ExtractionContext &ctx)`
- Source: `include/ingestion/workflow_engine.h`:318
- Brief: Run the workflow using an explicitly named profile (bypass auto-select).
- Parameters:
  - `profile_name` (const std::string &): Name of the profile.
  - `ctx` (ExtractionContext &): Input/output parameter.
- Return: Assembled BaseEntitySet on success, or an error.
- Details: Execute With Profile. profile_name Name of the profile to use (must be loaded). ctx Pipeline context. Assembled BaseEntitySet on success, or an error. profile_name Name of the profile. ctx Input/output parameter. Return value. Calls: lock(), findProfileByName(), tl::make_unexpected(), unlock(), runProfile().

#### `std::vector< std::string > listProfiles() const`
- Source: `include/ingestion/workflow_engine.h`:284
- Brief: List the names of all loaded profiles.
- Parameters: none

#### `Result< void > loadProfile(const std::string &yaml_path)`
- Source: `include/ingestion/workflow_engine.h`:260
- Brief: Load and validate a YAML workflow profile.
- Parameters:
  - `yaml_path` (const std::string &): Path to the yaml.
- Return: Error on I/O failure, YAML parse failure, or schema violation.
- Details: Load Profile. If a profile with the same name is already loaded the call is a no-op. yaml_path Absolute filesystem path to the profile YAML. Error on I/O failure, YAML parse failure, or schema violation. yaml_path Path to the yaml. Return value. Calls: file(), is_open(), tl::make_unexpected(), rdbuf(), str(), YAML::Load(), IsScalar(), empty().

#### `std::size_t loadProfilesFromDirectory(const std::string &directory_path)`
- Source: `include/ingestion/workflow_engine.h`:271
- Brief: Load all *.yaml profile files from a directory.
- Parameters:
  - `directory_path` (const std::string &): Path to the directory.
- Return: Number of profiles successfully loaded.
- Details: Load Profiles From Directory. Calls loadProfile() for each file; errors per-file are logged as warnings and do not abort the batch. directory_path Directory to scan. Number of profiles successfully loaded. directory_path Path to the directory. Return value. Calls: fs::directory_iterator(), is_regular_file(), path(), extension(), string(), loadProfile().

#### `WorkflowEngine & operator=(const WorkflowEngine &)=delete`
- Source: `include/ingestion/workflow_engine.h`:248
- Brief: n/a
- Parameters:
  - `<unnamed>` (const WorkflowEngine &): n/a

#### `const WorkflowProfile * selectProfile(const std::string &mime, const std::string &filename) const`
- Source: `include/ingestion/workflow_engine.h`:278
- Brief: Return the loaded profile that best matches mime and filename.
- Parameters:
  - `mime` (const std::string &): n/a
  - `filename` (const std::string &): n/a
- Details: Returns nullptr when no profile matches and no "default" profile exists.

#### `StepRegistry & stepRegistry()`
- Source: `include/ingestion/workflow_engine.h`:293
- Brief: Access the underlying step registry for custom registrations.
- Parameters: none
- Return: Return value.
- Details: Step Registry. Primarily used by tests and bootstrap code. Return value. Implements stepRegistry without additional internal calls.

#### `const StepRegistry & stepRegistry() const`
- Source: `include/ingestion/workflow_engine.h`:294
- Brief: n/a
- Parameters: none

#### `~WorkflowEngine()`
- Source: `include/ingestion/workflow_engine.h`:244
- Brief: n/a
- Parameters: none

### themis::ingestion::WorkflowEngine::Impl

#### `Impl()`
- Source: `src/ingestion/workflow_engine.cpp`:639
- Brief: n/a
- Parameters: none

#### `const WorkflowProfile * findProfileByName(const std::string &name) const`
- Source: `src/ingestion/workflow_engine.cpp`:644
- Brief: n/a
- Parameters:
  - `name` (const std::string &): n/a

#### `Result< BaseEntitySet > runProfile(const WorkflowProfile &profile, ExtractionContext &ctx)`
- Source: `src/ingestion/workflow_engine.cpp`:659
- Brief: Run Profile.
- Parameters:
  - `profile` (const WorkflowProfile &): Input parameter.
  - `ctx` (ExtractionContext &): Input/output parameter.
- Return: Return value.
- Details: profile Input parameter. ctx Input/output parameter. Return value. Calls: getStep(), skipOnFailure(), push_back(), tl::make_unexpected(), canHandle(), execute(), error(), message().

### themis::ingestion::builtin

#### `void collectPaths(const std::string &dir, std::vector< std::string > &out)`
- Source: `src/ingestion/steps/decompress_step.cpp`:76
- Brief: ───────────────────────────────────────────────────────────────────────────── Walk a directory tree and collect all regular file paths ─────────────────────────────────────────────────────────────────────────────
- Parameters:
  - `dir` (const std::string &): Input parameter.
  - `out` (std::vector< std::string > &): Input/output parameter.
- Details: dir Input parameter. out Input/output parameter. Calls: fs::recursive_directory_iterator(), is_regular_file(), push_back(), path(), string().

#### `std::shared_ptr< IIngestionStep > createChunkEmbedStep(std::shared_ptr< IEmbeddingBackend > backend=nullptr)`
- Source: `src/ingestion/steps/chunk_embed_step.cpp`:123
- Brief: Create a builtin.chunk_embed step.
- Parameters:
  - `backend` (std::shared_ptr< IEmbeddingBackend >): Input parameter.
- Return: Return value.
- Details: Create Chunk Embed Step. For every TextChunk in ctx.chunks, computes a dense embedding via backend and appends a VectorRecord to ctx.embeddings. If backend is nullptr, a NullEmbeddingBackend (768-d, zero vectors) is used automatically; isAvailable() will be false so no real inference occurs but the step succeeds without error — useful for tests. Config keys (all optional): skip_when_unavailable bool default true — if true and backend is unavailable, the step is a no-op instead of an error. dims number Hint for NullEmbeddingBackend dimensionality (default 768). backend Injectable IEmbeddingBackend; nullptr → NullEmbeddingBackend. backend Input parameter. Return value.

#### `std::shared_ptr< IIngestionStep > createChunkTtDecomposeStep(std::shared_ptr< ITensorDecompositionBackend > backend=nullptr)`
- Source: `src/ingestion/steps/chunk_tt_decompose_step.cpp`:173
- Brief: Create a builtin.chunk_tt_decompose step.
- Parameters:
  - `backend` (std::shared_ptr< ITensorDecompositionBackend >): Input parameter.
- Return: Return value.
- Details: Create Chunk Tt Decompose Step. For every VectorRecord in ctx.embeddings that passes the κ-gate, computes a Tensor-Train decomposition via backend and appends a TensorCoreRecord to ctx.tensor_cores. Ordering constraint: this step MUST run after builtin.chunk_embed so that ctx.embeddings is already populated. If backend is nullptr, a NullTensorDecompositionBackend (isAvailable() == false) is used; the step becomes a no-op unless skip_when_unavailable is set to false. Config keys (all optional): skip_when_unavailable bool default true epsilon number TT-SVD error tolerance ε (default 0.01) max_rank number Bond-dimension cap (0 = no cap, default 0) min_kappa number Minimum compression ratio for κ-gate (default 1.3; set 0.0 to decompose all) backend Injectable ITensorDecompositionBackend; nullptr → NullTensorDecompositionBackend. backend Input parameter. Return value.

#### `std::shared_ptr< IIngestionStep > createDecompressStep()`
- Source: `src/ingestion/steps/decompress_step.cpp`:218
- Brief: Create a builtin.decompress step.
- Parameters: none
- Return: Return value.
- Details: Create Decompress Step. Unpacks ZIP / tar / gzip archives without a FormatExtractor dependency. Uses fork/execvp to invoke unzip or tar from the system PATH. Populates ExtractionContext::extracted_file_paths with the paths of the files written to a temporary directory. Config keys (all optional): output_dir string Base directory for extraction (default: /tmp/themis_decompress_XXXXXX) max_depth number Maximum recursive unpack depth (default: 1, i.e. no recursion) Return value. Implements createDecompressStep without additional internal calls.

#### `std::shared_ptr< IIngestionStep > createLegalReferenceExtractorStep()`
- Source: `src/ingestion/steps/legal_reference_step.cpp`:96
- Brief: Create a builtin.legal_reference_extractor step.
- Parameters: none
- Return: Return value.
- Details: Create Legal Reference Extractor Step. Wraps AgenticReferenceValidator as a workflow step. Operates on ctx.raw_text; results are stored in: ctx.extra["legal_refs.extracted_count"] — total references found ctx.extra["legal_refs.dangling_count"] — unresolved references ctx.extra["legal_refs.warnings_json"] — JSON array of warning strings Dangling references also produce ctx.warnings entries for operator visibility. Config keys (all optional): known_laws array of strings Pre-populated law IDs (e.g. ["BImSchG","StGB"]) Return value. Implements createLegalReferenceExtractorStep without additional internal calls.

#### `std::shared_ptr< IIngestionStep > createLlmExtractStep(std::shared_ptr< ITextGenerationBackend > backend=nullptr)`
- Source: `src/ingestion/steps/llm_extract_step.cpp`:247
- Brief: Create a builtin.llm_extract step instance.
- Parameters:
  - `backend` (std::shared_ptr< ITextGenerationBackend >): Input parameter.
- Return: Return value.
- Details: Create Llm Extract Step. backend Optional ITextGenerationBackend. Pass nullptr to use the default NullTextGenerationBackend. backend Input parameter. Return value. Calls: std::move().

#### `std::shared_ptr< IIngestionStep > createNerDeStep(std::shared_ptr< ITextGenerationBackend > backend=nullptr)`
- Source: `src/ingestion/steps/ner_step.cpp`:319
- Brief: Create a builtin.ner_de step instance.
- Parameters:
  - `backend` (std::shared_ptr< ITextGenerationBackend >): Input parameter.
- Return: Return value.
- Details: Create Ner De Step. Factory function that allows test code and runtime bootstrap to obtain a NerDeStep without coupling to its class definition (which lives entirely in the .cpp file to avoid polluting the public API surface). backend Optional ITextGenerationBackend for LLM-backed NER. Pass nullptr to use the default NullTextGenerationBackend. backend Input parameter. Return value. Calls: std::move().

#### `std::shared_ptr< IIngestionStep > createParseArchiveStep(std::shared_ptr< IFormatExtractor > extractor=nullptr)`
- Source: `src/ingestion/steps/format_parse_step.cpp`:310
- Brief: Create a builtin.parse_archive step.
- Parameters:
  - `extractor` (std::shared_ptr< IFormatExtractor >): Input parameter.
- Return: Return value.
- Details: Create Parse Archive Step. Unpacks ZIP/TAR/… archives to a temporary directory and populates ExtractionContext::extracted_file_paths for recursive ingestion. extractor An IFormatExtractor that handles archive MIME types. extractor Input parameter. Return value.

#### `std::shared_ptr< IIngestionStep > createParseAudioStep(std::shared_ptr< IFormatExtractor > extractor=nullptr)`
- Source: `src/ingestion/steps/format_parse_step.cpp`:321
- Brief: Create a builtin.parse_audio step.
- Parameters:
  - `extractor` (std::shared_ptr< IFormatExtractor >): Input parameter.
- Return: Return value.
- Details: Create Parse Audio Step. Transcribes audio to text via the STT (Whisper/FFmpeg) backend. Only active when THEMIS_ENABLE_VOICE_ASSISTANT is ON. extractor An IFormatExtractor that handles audio/* MIME types. extractor Input parameter. Return value.

#### `std::shared_ptr< IIngestionStep > createParseImageStep(std::shared_ptr< IFormatExtractor > extractor=nullptr)`
- Source: `src/ingestion/steps/format_parse_step.cpp`:299
- Brief: Create a builtin.parse_image step.
- Parameters:
  - `extractor` (std::shared_ptr< IFormatExtractor >): Input parameter.
- Return: Return value.
- Details: Create Parse Image Step. Extracts EXIF metadata and (optionally) OCR-derived text. extractor An IFormatExtractor that handles image/* MIME types. extractor Input parameter. Return value.

#### `std::shared_ptr< IIngestionStep > createParseOfficeStep(std::shared_ptr< IFormatExtractor > extractor=nullptr)`
- Source: `src/ingestion/steps/format_parse_step.cpp`:288
- Brief: Create a builtin.parse_office step.
- Parameters:
  - `extractor` (std::shared_ptr< IFormatExtractor >): Input parameter.
- Return: Return value.
- Details: Create Parse Office Step. Handles DOCX, XLSX, PPTX, ODF, and legacy Office formats. extractor An IFormatExtractor that handles Office MIME types. extractor Input parameter. Return value.

#### `std::shared_ptr< IIngestionStep > createParsePdfStep(std::shared_ptr< IFormatExtractor > extractor=nullptr)`
- Source: `src/ingestion/steps/format_parse_step.cpp`:277
- Brief: Create a builtin.parse_pdf step.
- Parameters:
  - `extractor` (std::shared_ptr< IFormatExtractor >): Input parameter.
- Return: Return value.
- Details: ───────────────────────────────────────────────────────────────────────────── Factory functions (declared in builtin_step_factories. extractor An IFormatExtractor that handles "application/pdf". Pass nullptr to create a disabled step (canHandle() will return false; step is silently skipped). extractor Input parameter. Return value. h) ─────────────────────────────────────────────────────────────────────────────

#### `std::shared_ptr< IIngestionStep > createParseTextStep()`
- Source: `src/ingestion/steps/parse_text_step.cpp`:76
- Brief: Create a builtin.parse_text step.
- Parameters: none
- Details: Reads plain text from ExtractionContext::manifest.original_path and stores it in ExtractionContext::raw_text when no earlier step has already loaded the document body. This step has no external backend dependency and is safe to register in the default WorkflowEngine bootstrap.

#### `std::shared_ptr< IIngestionStep > createTensorCoreBridgeStep(std::shared_ptr< ITensorCoreBridge > sink=nullptr)`
- Source: `src/ingestion/steps/tensor_core_bridge_step.cpp`:148
- Brief: Create a builtin.tensor_core_bridge step.
- Parameters:
  - `sink` (std::shared_ptr< ITensorCoreBridge >): Input parameter.
- Return: Return value.
- Details: Create Tensor Core Bridge Step. For every TensorCoreRecord in ctx.tensor_cores, calls sink->write(record, tenant_id) to persist the pre-computed TT-cores. Ordering constraint: this step MUST run after builtin.chunk_tt_decompose so that ctx.tensor_cores is already populated. If sink is nullptr, an InMemoryTensorCoreBridge is used; records are never persisted across restarts (suitable only for tests). Config keys (all optional): tenant_id string Overrides tenant resolution when non-empty. Falls back to ctx.extra["tenant_id"], then to "default". skip_empty bool Skip records with empty serialized_train (default true). fail_on_write_error bool Propagate write errors as step failures (default false — records warned but skipped). require_persistent_sink bool Abort step when the sink is InMemoryTensorCoreBridge (default false). sink Injectable ITensorCoreBridge; nullptr → InMemoryTensorCoreBridge. sink Input parameter. Return value.

#### `bool runProcess(const std::vector< const char * > &argv_vec)`
- Source: `src/ingestion/steps/decompress_step.cpp`:41
- Brief: ───────────────────────────────────────────────────────────────────────────── Internal helper: fork/execvp without shell ─────────────────────────────────────────────────────────────────────────────
- Parameters:
  - `argv_vec` (const std::vector< const char * > &): Input parameter.
- Return: True when the operation succeeds.
- Details: argv_vec Input parameter. True when the operation succeeds. Calls: defined(), push_back(), fork(), execvp(), data(), _exit(), waitpid(), WIFEXITED().

#### `bool setStepBackend(IIngestionStep *step, std::shared_ptr< ITextGenerationBackend > backend)`
- Source: `src/ingestion/steps/ner_step.cpp`:331
- Brief: Set the ITextGenerationBackend on a step created by the factories above.
- Parameters:
  - `step` (IIngestionStep *): Input/output parameter.
  - `backend` (std::shared_ptr< ITextGenerationBackend >): Input parameter.
- Return: True when the operation succeeds.
- Details: Set Step Backend. Both NerDeStep and LlmExtractStep expose a setBackend() member. This helper casts the base pointer and calls it, enabling tests and the IngestionManager to inject a backend after the step has been registered. Returns false when the step does not support backend injection (e.g. steps from third-party DLL plugins). step Input/output parameter. backend Input parameter. True when the operation succeeds. Calls: ITextGenerationBackendAware::setTextGenerationBackend().

#### `IIngestionStep * themis_create_step_parse_text()`
- Source: `src/ingestion/steps/parse_text_step.cpp`:86
- Brief: Themis create step parse text.
- Parameters: none
- Return: Pointer to the result.
- Details: Pointer to the result. Calls: ParseTextStep().

#### `void themis_destroy_step_parse_text(IIngestionStep *p)`
- Source: `src/ingestion/steps/parse_text_step.cpp`:94
- Brief: Themis destroy step parse text.
- Parameters:
  - `p` (IIngestionStep *): Input/output parameter.
- Details: p Input/output parameter. Implements themis_destroy_step_parse_text without additional internal calls.

### themis::ingestion::builtin::BaseEntityAssemblerStep

#### `void dedupById(ExtractionContext &ctx)`
- Source: `src/ingestion/steps/base_entity_assembler_step.cpp`:62
- Brief: Dedup By Id.
- Parameters:
  - `ctx` (ExtractionContext &): Input/output parameter.
- Details: ctx Input/output parameter. Calls: reserve(), size(), find(), end(), push_back(), std::move().

#### `Result< void > execute(ExtractionContext &ctx, const StepConfig &cfg) override`
- Source: `src/ingestion/steps/base_entity_assembler_step.cpp`:37
- Brief: Execute the step, enriching ctx in-place.
- Parameters:
  - `ctx` (ExtractionContext &): Shared pipeline context — modified in-place.
  - `config` (const StepConfig &): Step configuration parsed from the YAML profile.
- Return: Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.
- Details: The step reads any fields it needs from ctx and appends results to the appropriate collections (e.g. ctx.entities, ctx.chunks). It must not clear or overwrite data written by preceding steps. ctx Shared pipeline context — modified in-place. config Step configuration parsed from the YAML profile. Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.

#### `plugins::PluginCapabilities getCapabilities() const override`
- Source: `src/ingestion/steps/base_entity_assembler_step.cpp`:30
- Brief: n/a
- Parameters: none

#### `void * getInstance() override`
- Source: `src/ingestion/steps/base_entity_assembler_step.cpp`:33
- Brief: n/a
- Parameters: none

#### `const char * getName() const override`
- Source: `src/ingestion/steps/base_entity_assembler_step.cpp`:26
- Brief: n/a
- Parameters: none

#### `const char * getVersion() const override`
- Source: `src/ingestion/steps/base_entity_assembler_step.cpp`:29
- Brief: n/a
- Parameters: none

#### `bool initialize(const char *) override`
- Source: `src/ingestion/steps/base_entity_assembler_step.cpp`:31
- Brief: n/a
- Parameters:
  - `<unnamed>` (const char *): n/a

#### `void shutdown() override`
- Source: `src/ingestion/steps/base_entity_assembler_step.cpp`:32
- Brief: n/a
- Parameters: none

#### `std::vector< std::string > supportedMimeTypes() const override`
- Source: `src/ingestion/steps/base_entity_assembler_step.cpp`:35
- Brief: Returns the MIME types this step can process.
- Parameters: none
- Details: An empty vector means "any MIME type". Used by canHandle() default implementation. Override canHandle() directly for more complex logic.

### themis::ingestion::builtin::ChunkEmbedStep

#### `ChunkEmbedStep(std::shared_ptr< IEmbeddingBackend > backend)`
- Source: `src/ingestion/steps/chunk_embed_step.cpp`:31
- Brief: Chunk Embed Step.
- Parameters:
  - `backend` (std::shared_ptr< IEmbeddingBackend >): Input parameter.
- Return: Return value.
- Details: backend Input parameter. Return value.

#### `Result< void > execute(ExtractionContext &ctx, const StepConfig &cfg) override`
- Source: `src/ingestion/steps/chunk_embed_step.cpp`:44
- Brief: Execute the step, enriching ctx in-place.
- Parameters:
  - `ctx` (ExtractionContext &): Shared pipeline context — modified in-place.
  - `config` (const StepConfig &): Step configuration parsed from the YAML profile.
- Return: Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.
- Details: The step reads any fields it needs from ctx and appends results to the appropriate collections (e.g. ctx.entities, ctx.chunks). It must not clear or overwrite data written by preceding steps. ctx Shared pipeline context — modified in-place. config Step configuration parsed from the YAML profile. Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.

#### `plugins::PluginCapabilities getCapabilities() const override`
- Source: `src/ingestion/steps/chunk_embed_step.cpp`:37
- Brief: n/a
- Parameters: none

#### `void * getInstance() override`
- Source: `src/ingestion/steps/chunk_embed_step.cpp`:40
- Brief: n/a
- Parameters: none

#### `const char * getName() const override`
- Source: `src/ingestion/steps/chunk_embed_step.cpp`:35
- Brief: n/a
- Parameters: none

#### `const char * getVersion() const override`
- Source: `src/ingestion/steps/chunk_embed_step.cpp`:36
- Brief: n/a
- Parameters: none

#### `bool initialize(const char *) override`
- Source: `src/ingestion/steps/chunk_embed_step.cpp`:38
- Brief: n/a
- Parameters:
  - `<unnamed>` (const char *): n/a

#### `void shutdown() override`
- Source: `src/ingestion/steps/chunk_embed_step.cpp`:39
- Brief: n/a
- Parameters: none

#### `std::vector< std::string > supportedMimeTypes() const override`
- Source: `src/ingestion/steps/chunk_embed_step.cpp`:42
- Brief: Returns the MIME types this step can process.
- Parameters: none
- Details: An empty vector means "any MIME type". Used by canHandle() default implementation. Override canHandle() directly for more complex logic.

### themis::ingestion::builtin::ChunkTextStep

#### `void chunkBySection(ExtractionContext &ctx)`
- Source: `src/ingestion/steps/chunk_text_step.cpp`:65
- Brief: ── §-aware section chunking ───────────────────────────────────────────
- Parameters:
  - `ctx` (ExtractionContext &): Input/output parameter.
- Details: ctx Input/output parameter. Calls: section_re(), it(), begin(), end(), substr(), push_back(), std::move(), position().

#### `void chunkBySentence(ExtractionContext &ctx, std::size_t max_size, std::size_t overlap)`
- Source: `src/ingestion/steps/chunk_text_step.cpp`:111
- Brief: ── Sentence chunking ──────────────────────────────────────────────────
- Parameters:
  - `ctx` (ExtractionContext &): Input/output parameter.
  - `max_size` (std::size_t): Input parameter.
  - `overlap` (std::size_t): Input parameter.
- Details: ctx Input/output parameter. max_size Input parameter. overlap Input parameter. Calls: empty(), size(), push_back(), std::move(), substr(), clear(), emit().

#### `void chunkFixed(ExtractionContext &ctx, std::size_t size, std::size_t overlap)`
- Source: `src/ingestion/steps/chunk_text_step.cpp`:172
- Brief: ── Fixed-size chunking ────────────────────────────────────────────────
- Parameters:
  - `ctx` (ExtractionContext &): Input/output parameter.
  - `size` (std::size_t): Input parameter.
  - `overlap` (std::size_t): Input parameter.
- Details: ctx Input/output parameter. size Input parameter. overlap Input parameter. Calls: size(), std::min(), substr(), push_back(), std::move().

#### `Result< void > execute(ExtractionContext &ctx, const StepConfig &cfg) override`
- Source: `src/ingestion/steps/chunk_text_step.cpp`:35
- Brief: Execute the step, enriching ctx in-place.
- Parameters:
  - `ctx` (ExtractionContext &): Shared pipeline context — modified in-place.
  - `config` (const StepConfig &): Step configuration parsed from the YAML profile.
- Return: Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.
- Details: The step reads any fields it needs from ctx and appends results to the appropriate collections (e.g. ctx.entities, ctx.chunks). It must not clear or overwrite data written by preceding steps. ctx Shared pipeline context — modified in-place. config Step configuration parsed from the YAML profile. Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.

#### `plugins::PluginCapabilities getCapabilities() const override`
- Source: `src/ingestion/steps/chunk_text_step.cpp`:28
- Brief: n/a
- Parameters: none

#### `void * getInstance() override`
- Source: `src/ingestion/steps/chunk_text_step.cpp`:31
- Brief: n/a
- Parameters: none

#### `const char * getName() const override`
- Source: `src/ingestion/steps/chunk_text_step.cpp`:26
- Brief: n/a
- Parameters: none

#### `const char * getVersion() const override`
- Source: `src/ingestion/steps/chunk_text_step.cpp`:27
- Brief: n/a
- Parameters: none

#### `bool initialize(const char *) override`
- Source: `src/ingestion/steps/chunk_text_step.cpp`:29
- Brief: n/a
- Parameters:
  - `<unnamed>` (const char *): n/a

#### `void shutdown() override`
- Source: `src/ingestion/steps/chunk_text_step.cpp`:30
- Brief: n/a
- Parameters: none

#### `std::vector< std::string > supportedMimeTypes() const override`
- Source: `src/ingestion/steps/chunk_text_step.cpp`:33
- Brief: Returns the MIME types this step can process.
- Parameters: none
- Details: An empty vector means "any MIME type". Used by canHandle() default implementation. Override canHandle() directly for more complex logic.

### themis::ingestion::builtin::ChunkTtDecomposeStep

#### `ChunkTtDecomposeStep(std::shared_ptr< ITensorDecompositionBackend > backend)`
- Source: `src/ingestion/steps/chunk_tt_decompose_step.cpp`:31
- Brief: Chunk Tt Decompose Step.
- Parameters:
  - `backend` (std::shared_ptr< ITensorDecompositionBackend >): Input parameter.
- Return: Return value.
- Details: backend Input parameter. Return value.

#### `Result< void > execute(ExtractionContext &ctx, const StepConfig &cfg) override`
- Source: `src/ingestion/steps/chunk_tt_decompose_step.cpp`:45
- Brief: Execute the step, enriching ctx in-place.
- Parameters:
  - `ctx` (ExtractionContext &): Shared pipeline context — modified in-place.
  - `config` (const StepConfig &): Step configuration parsed from the YAML profile.
- Return: Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.
- Details: The step reads any fields it needs from ctx and appends results to the appropriate collections (e.g. ctx.entities, ctx.chunks). It must not clear or overwrite data written by preceding steps. ctx Shared pipeline context — modified in-place. config Step configuration parsed from the YAML profile. Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.

#### `plugins::PluginCapabilities getCapabilities() const override`
- Source: `src/ingestion/steps/chunk_tt_decompose_step.cpp`:38
- Brief: n/a
- Parameters: none

#### `void * getInstance() override`
- Source: `src/ingestion/steps/chunk_tt_decompose_step.cpp`:41
- Brief: n/a
- Parameters: none

#### `const char * getName() const override`
- Source: `src/ingestion/steps/chunk_tt_decompose_step.cpp`:36
- Brief: n/a
- Parameters: none

#### `const char * getVersion() const override`
- Source: `src/ingestion/steps/chunk_tt_decompose_step.cpp`:37
- Brief: n/a
- Parameters: none

#### `bool initialize(const char *) override`
- Source: `src/ingestion/steps/chunk_tt_decompose_step.cpp`:39
- Brief: n/a
- Parameters:
  - `<unnamed>` (const char *): n/a

#### `void shutdown() override`
- Source: `src/ingestion/steps/chunk_tt_decompose_step.cpp`:40
- Brief: n/a
- Parameters: none

#### `std::vector< std::string > supportedMimeTypes() const override`
- Source: `src/ingestion/steps/chunk_tt_decompose_step.cpp`:43
- Brief: Returns the MIME types this step can process.
- Parameters: none
- Details: An empty vector means "any MIME type". Used by canHandle() default implementation. Override canHandle() directly for more complex logic.

### themis::ingestion::builtin::DecompressStep

#### `Result< void > execute(ExtractionContext &ctx, const StepConfig &cfg) override`
- Source: `src/ingestion/steps/decompress_step.cpp`:113
- Brief: Execute the step, enriching ctx in-place.
- Parameters:
  - `ctx` (ExtractionContext &): Shared pipeline context — modified in-place.
  - `config` (const StepConfig &): Step configuration parsed from the YAML profile.
- Return: Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.
- Details: The step reads any fields it needs from ctx and appends results to the appropriate collections (e.g. ctx.entities, ctx.chunks). It must not clear or overwrite data written by preceding steps. ctx Shared pipeline context — modified in-place. config Step configuration parsed from the YAML profile. Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.

#### `plugins::PluginCapabilities getCapabilities() const override`
- Source: `src/ingestion/steps/decompress_step.cpp`:96
- Brief: n/a
- Parameters: none

#### `void * getInstance() override`
- Source: `src/ingestion/steps/decompress_step.cpp`:99
- Brief: n/a
- Parameters: none

#### `const char * getName() const override`
- Source: `src/ingestion/steps/decompress_step.cpp`:94
- Brief: n/a
- Parameters: none

#### `const char * getVersion() const override`
- Source: `src/ingestion/steps/decompress_step.cpp`:95
- Brief: n/a
- Parameters: none

#### `bool initialize(const char *) override`
- Source: `src/ingestion/steps/decompress_step.cpp`:97
- Brief: n/a
- Parameters:
  - `<unnamed>` (const char *): n/a

#### `void shutdown() override`
- Source: `src/ingestion/steps/decompress_step.cpp`:98
- Brief: n/a
- Parameters: none

#### `std::vector< std::string > supportedMimeTypes() const override`
- Source: `src/ingestion/steps/decompress_step.cpp`:101
- Brief: Returns the MIME types this step can process.
- Parameters: none
- Details: An empty vector means "any MIME type". Used by canHandle() default implementation. Override canHandle() directly for more complex logic.

### themis::ingestion::builtin::DeonticStep

#### `DeonticStep(std::shared_ptr< ITextGenerationBackend > backend=nullptr)`
- Source: `src/ingestion/steps/deontic_step.cpp`:27
- Brief: n/a
- Parameters:
  - `backend` (std::shared_ptr< ITextGenerationBackend >): n/a

#### `Result< void > execute(ExtractionContext &ctx, const StepConfig &cfg) override`
- Source: `src/ingestion/steps/deontic_step.cpp`:52
- Brief: Execute the step, enriching ctx in-place.
- Parameters:
  - `ctx` (ExtractionContext &): Shared pipeline context — modified in-place.
  - `config` (const StepConfig &): Step configuration parsed from the YAML profile.
- Return: Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.
- Details: The step reads any fields it needs from ctx and appends results to the appropriate collections (e.g. ctx.entities, ctx.chunks). It must not clear or overwrite data written by preceding steps. ctx Shared pipeline context — modified in-place. config Step configuration parsed from the YAML profile. Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.

#### `plugins::PluginCapabilities getCapabilities() const override`
- Source: `src/ingestion/steps/deontic_step.cpp`:36
- Brief: n/a
- Parameters: none

#### `void * getInstance() override`
- Source: `src/ingestion/steps/deontic_step.cpp`:39
- Brief: n/a
- Parameters: none

#### `const char * getName() const override`
- Source: `src/ingestion/steps/deontic_step.cpp`:34
- Brief: n/a
- Parameters: none

#### `const char * getVersion() const override`
- Source: `src/ingestion/steps/deontic_step.cpp`:35
- Brief: n/a
- Parameters: none

#### `bool initialize(const char *) override`
- Source: `src/ingestion/steps/deontic_step.cpp`:37
- Brief: n/a
- Parameters:
  - `<unnamed>` (const char *): n/a

#### `void setBackend(std::shared_ptr< ITextGenerationBackend > b)`
- Source: `src/ingestion/steps/deontic_step.cpp`:48
- Brief: Inject backend after construction (used by WorkflowEngine / IngestionManager).
- Parameters:
  - `b` (std::shared_ptr< ITextGenerationBackend >): Input parameter.
- Details: b Input parameter. Calls: std::move().

#### `void shutdown() override`
- Source: `src/ingestion/steps/deontic_step.cpp`:38
- Brief: n/a
- Parameters: none

#### `std::vector< std::string > supportedMimeTypes() const override`
- Source: `src/ingestion/steps/deontic_step.cpp`:41
- Brief: Returns the MIME types this step can process.
- Parameters: none
- Details: An empty vector means "any MIME type". Used by canHandle() default implementation. Override canHandle() directly for more complex logic.

### themis::ingestion::builtin::FormatParseStepBase

#### `FormatParseStepBase(std::shared_ptr< IFormatExtractor > extractor, const char *plugin_name)`
- Source: `src/ingestion/steps/format_parse_step.cpp`:58
- Brief: Format Parse Step Base.
- Parameters:
  - `extractor` (std::shared_ptr< IFormatExtractor >): Input parameter.
  - `plugin_name` (const char *): Name of the plugin.
- Return: Return value.
- Details: extractor Input parameter. plugin_name Name of the plugin. Return value.

#### `bool canHandle(const ExtractionContext &ctx) const override`
- Source: `src/ingestion/steps/format_parse_step.cpp`:73
- Brief: Returns true when this step can process the current context.
- Parameters:
  - `ctx` (const ExtractionContext &): n/a
- Details: Default: returns true when supportedMimeTypes() is empty (all MIMEs accepted) or when ctx.manifest.detected_mime matches any entry in supportedMimeTypes(). Override for custom capability checks (e.g. "only run if raw_text is empty", "only run for files < 10 MB").

#### `Result< void > execute(ExtractionContext &ctx, const StepConfig &) override`
- Source: `src/ingestion/steps/format_parse_step.cpp`:94
- Brief: Execute the step, enriching ctx in-place.
- Parameters:
  - `ctx` (ExtractionContext &): Shared pipeline context — modified in-place.
  - `config` (const StepConfig &): Step configuration parsed from the YAML profile.
- Return: Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.
- Details: The step reads any fields it needs from ctx and appends results to the appropriate collections (e.g. ctx.entities, ctx.chunks). It must not clear or overwrite data written by preceding steps. ctx Shared pipeline context — modified in-place. config Step configuration parsed from the YAML profile. Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.

#### `plugins::PluginCapabilities getCapabilities() const override`
- Source: `src/ingestion/steps/format_parse_step.cpp`:67
- Brief: n/a
- Parameters: none

#### `void * getInstance() override`
- Source: `src/ingestion/steps/format_parse_step.cpp`:70
- Brief: n/a
- Parameters: none

#### `const char * getName() const override`
- Source: `src/ingestion/steps/format_parse_step.cpp`:65
- Brief: n/a
- Parameters: none

#### `const char * getVersion() const override`
- Source: `src/ingestion/steps/format_parse_step.cpp`:66
- Brief: n/a
- Parameters: none

#### `bool initialize(const char *) override`
- Source: `src/ingestion/steps/format_parse_step.cpp`:68
- Brief: n/a
- Parameters:
  - `<unnamed>` (const char *): n/a

#### `void postProcess(ExtractionContext &, FormatExtractResult &)`
- Source: `src/ingestion/steps/format_parse_step.cpp`:176
- Brief: Post Process.
- Parameters:
  - `<unnamed>` (ExtractionContext &): n/a
  - `<unnamed>` (FormatExtractResult &): n/a
- Details: param Input/output parameter. param Input/output parameter. Implements postProcess without additional internal calls.

#### `void shutdown() override`
- Source: `src/ingestion/steps/format_parse_step.cpp`:69
- Brief: n/a
- Parameters: none

#### `std::vector< std::string > supportedMimeTypes() const override`
- Source: `src/ingestion/steps/format_parse_step.cpp`:89
- Brief: Returns the MIME types this step can process.
- Parameters: none
- Details: An empty vector means "any MIME type". Used by canHandle() default implementation. Override canHandle() directly for more complex logic.

### themis::ingestion::builtin::LegalMetadataStep

#### `Result< void > execute(ExtractionContext &ctx, const StepConfig &cfg) override`
- Source: `src/ingestion/steps/legal_metadata_step.cpp`:34
- Brief: Execute the step, enriching ctx in-place.
- Parameters:
  - `ctx` (ExtractionContext &): Shared pipeline context — modified in-place.
  - `config` (const StepConfig &): Step configuration parsed from the YAML profile.
- Return: Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.
- Details: The step reads any fields it needs from ctx and appends results to the appropriate collections (e.g. ctx.entities, ctx.chunks). It must not clear or overwrite data written by preceding steps. ctx Shared pipeline context — modified in-place. config Step configuration parsed from the YAML profile. Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.

#### `void extractByPattern(ExtractionContext &ctx, const std::string &pattern, EntityType entity_type, const std::string &prop_key, const std::string &id_prefix)`
- Source: `src/ingestion/steps/legal_metadata_step.cpp`:73
- Brief: Extract By Pattern.
- Parameters:
  - `ctx` (ExtractionContext &): Input/output parameter.
  - `pattern` (const std::string &): Input parameter.
  - `entity_type` (EntityType): Input parameter.
  - `prop_key` (const std::string &): Input parameter.
  - `id_prefix` (const std::string &): Input parameter.
- Details: ctx Input/output parameter. pattern Input parameter. entity_type Input parameter. prop_key Input parameter. id_prefix Input parameter. Calls: re(), std::sregex_iterator(), begin(), end(), str(), std::to_string(), push_back(), std::move().

#### `plugins::PluginCapabilities getCapabilities() const override`
- Source: `src/ingestion/steps/legal_metadata_step.cpp`:27
- Brief: n/a
- Parameters: none

#### `void * getInstance() override`
- Source: `src/ingestion/steps/legal_metadata_step.cpp`:30
- Brief: n/a
- Parameters: none

#### `const char * getName() const override`
- Source: `src/ingestion/steps/legal_metadata_step.cpp`:25
- Brief: n/a
- Parameters: none

#### `const char * getVersion() const override`
- Source: `src/ingestion/steps/legal_metadata_step.cpp`:26
- Brief: n/a
- Parameters: none

#### `bool initialize(const char *) override`
- Source: `src/ingestion/steps/legal_metadata_step.cpp`:28
- Brief: n/a
- Parameters:
  - `<unnamed>` (const char *): n/a

#### `void shutdown() override`
- Source: `src/ingestion/steps/legal_metadata_step.cpp`:29
- Brief: n/a
- Parameters: none

#### `std::vector< std::string > supportedMimeTypes() const override`
- Source: `src/ingestion/steps/legal_metadata_step.cpp`:32
- Brief: Returns the MIME types this step can process.
- Parameters: none
- Details: An empty vector means "any MIME type". Used by canHandle() default implementation. Override canHandle() directly for more complex logic.

### themis::ingestion::builtin::LegalReferenceExtractorStep

#### `Result< void > execute(ExtractionContext &ctx, const StepConfig &cfg) override`
- Source: `src/ingestion/steps/legal_reference_step.cpp`:35
- Brief: Execute the step, enriching ctx in-place.
- Parameters:
  - `ctx` (ExtractionContext &): Shared pipeline context — modified in-place.
  - `config` (const StepConfig &): Step configuration parsed from the YAML profile.
- Return: Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.
- Details: The step reads any fields it needs from ctx and appends results to the appropriate collections (e.g. ctx.entities, ctx.chunks). It must not clear or overwrite data written by preceding steps. ctx Shared pipeline context — modified in-place. config Step configuration parsed from the YAML profile. Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.

#### `plugins::PluginCapabilities getCapabilities() const override`
- Source: `src/ingestion/steps/legal_reference_step.cpp`:28
- Brief: n/a
- Parameters: none

#### `void * getInstance() override`
- Source: `src/ingestion/steps/legal_reference_step.cpp`:31
- Brief: n/a
- Parameters: none

#### `const char * getName() const override`
- Source: `src/ingestion/steps/legal_reference_step.cpp`:26
- Brief: n/a
- Parameters: none

#### `const char * getVersion() const override`
- Source: `src/ingestion/steps/legal_reference_step.cpp`:27
- Brief: n/a
- Parameters: none

#### `bool initialize(const char *) override`
- Source: `src/ingestion/steps/legal_reference_step.cpp`:29
- Brief: n/a
- Parameters:
  - `<unnamed>` (const char *): n/a

#### `void shutdown() override`
- Source: `src/ingestion/steps/legal_reference_step.cpp`:30
- Brief: n/a
- Parameters: none

#### `std::vector< std::string > supportedMimeTypes() const override`
- Source: `src/ingestion/steps/legal_reference_step.cpp`:33
- Brief: Returns the MIME types this step can process.
- Parameters: none
- Details: An empty vector means "any MIME type". Used by canHandle() default implementation. Override canHandle() directly for more complex logic.

### themis::ingestion::builtin::LlmExtractStep

#### `LlmExtractStep(std::shared_ptr< ITextGenerationBackend > backend=nullptr)`
- Source: `src/ingestion/steps/llm_extract_step.cpp`:32
- Brief: n/a
- Parameters:
  - `backend` (std::shared_ptr< ITextGenerationBackend >): n/a

#### `bool canHandle(const ExtractionContext &ctx) const override`
- Source: `src/ingestion/steps/llm_extract_step.cpp`:48
- Brief: Returns true when this step can process the current context.
- Parameters:
  - `ctx` (const ExtractionContext &): n/a
- Details: Default: returns true when supportedMimeTypes() is empty (all MIMEs accepted) or when ctx.manifest.detected_mime matches any entry in supportedMimeTypes(). Override for custom capability checks (e.g. "only run if raw_text is empty", "only run for files < 10 MB").

#### `EntityType entityTypeFromStr(const std::string &s)`
- Source: `src/ingestion/steps/llm_extract_step.cpp`:148
- Brief: Entity Type From Str.
- Parameters:
  - `s` (const std::string &): Input parameter.
- Return: Return value.
- Details: s Input parameter. Return value. Implements entityTypeFromStr without additional internal calls.

#### `Result< void > execute(ExtractionContext &ctx, const StepConfig &cfg) override`
- Source: `src/ingestion/steps/llm_extract_step.cpp`:63
- Brief: Execute the step, enriching ctx in-place.
- Parameters:
  - `ctx` (ExtractionContext &): Shared pipeline context — modified in-place.
  - `config` (const StepConfig &): Step configuration parsed from the YAML profile.
- Return: Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.
- Details: The step reads any fields it needs from ctx and appends results to the appropriate collections (e.g. ctx.entities, ctx.chunks). It must not clear or overwrite data written by preceding steps. ctx Shared pipeline context — modified in-place. config Step configuration parsed from the YAML profile. Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.

#### `plugins::PluginCapabilities getCapabilities() const override`
- Source: `src/ingestion/steps/llm_extract_step.cpp`:41
- Brief: n/a
- Parameters: none

#### `void * getInstance() override`
- Source: `src/ingestion/steps/llm_extract_step.cpp`:44
- Brief: n/a
- Parameters: none

#### `const char * getName() const override`
- Source: `src/ingestion/steps/llm_extract_step.cpp`:39
- Brief: n/a
- Parameters: none

#### `const char * getVersion() const override`
- Source: `src/ingestion/steps/llm_extract_step.cpp`:40
- Brief: n/a
- Parameters: none

#### `bool initialize(const char *) override`
- Source: `src/ingestion/steps/llm_extract_step.cpp`:42
- Brief: n/a
- Parameters:
  - `<unnamed>` (const char *): n/a

#### `void parseAndAppendEntities(ExtractionContext &ctx, const std::string &response, const std::string &default_etype, const std::string &step_name, double min_conf)`
- Source: `src/ingestion/steps/llm_extract_step.cpp`:188
- Brief: Parse And Append Entities.
- Parameters:
  - `ctx` (ExtractionContext &): Input/output parameter.
  - `response` (const std::string &): Input parameter.
  - `default_etype` (const std::string &): Input parameter.
  - `step_name` (const std::string &): Name of the step.
  - `min_conf` (double): Input parameter.
- Details: ctx Input/output parameter. response Input parameter. default_etype Input parameter. step_name Name of the step. min_conf Input parameter. Calls: json::parse(), is_array(), value(), empty(), entityTypeFromStr(), std::to_string(), push_back(), std::move().

#### `std::string replaceAll(std::string str, const std::string &from, const std::string &to)`
- Source: `src/ingestion/steps/llm_extract_step.cpp`:131
- Brief: Replace All.
- Parameters:
  - `str` (std::string): Input parameter.
  - `from` (const std::string &): Input parameter.
  - `to` (const std::string &): Input parameter.
- Return: Return value.
- Details: str Input parameter. from Input parameter. to Input parameter. Return value. Calls: find(), replace(), size().

#### `void setTextGenerationBackend(std::shared_ptr< ITextGenerationBackend > b) override`
- Source: `src/ingestion/steps/llm_extract_step.cpp`:58
- Brief: Set Backend.
- Parameters:
  - `b` (std::shared_ptr< ITextGenerationBackend >): Input parameter.
- Details: b Input parameter. Calls: std::move().

#### `void shutdown() override`
- Source: `src/ingestion/steps/llm_extract_step.cpp`:43
- Brief: n/a
- Parameters: none

#### `std::vector< std::string > supportedMimeTypes() const override`
- Source: `src/ingestion/steps/llm_extract_step.cpp`:46
- Brief: Returns the MIME types this step can process.
- Parameters: none
- Details: An empty vector means "any MIME type". Used by canHandle() default implementation. Override canHandle() directly for more complex logic.

### themis::ingestion::builtin::NerDeStep

#### `NerDeStep(std::shared_ptr< ITextGenerationBackend > backend=nullptr)`
- Source: `src/ingestion/steps/ner_step.cpp`:182
- Brief: n/a
- Parameters:
  - `backend` (std::shared_ptr< ITextGenerationBackend >): n/a

#### `void appendEntity(ExtractionContext &ctx, const std::string &text, const std::string &etype_str, const std::string &section_ref, double confidence, const std::string &source_tag) const`
- Source: `src/ingestion/steps/ner_step.cpp`:273
- Brief: n/a
- Parameters:
  - `ctx` (ExtractionContext &): n/a
  - `text` (const std::string &): n/a
  - `etype_str` (const std::string &): n/a
  - `section_ref` (const std::string &): n/a
  - `confidence` (double): n/a
  - `source_tag` (const std::string &): n/a

#### `Result< void > execute(ExtractionContext &ctx, const StepConfig &cfg) override`
- Source: `src/ingestion/steps/ner_step.cpp`:207
- Brief: Execute the step, enriching ctx in-place.
- Parameters:
  - `ctx` (ExtractionContext &): Shared pipeline context — modified in-place.
  - `config` (const StepConfig &): Step configuration parsed from the YAML profile.
- Return: Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.
- Details: The step reads any fields it needs from ctx and appends results to the appropriate collections (e.g. ctx.entities, ctx.chunks). It must not clear or overwrite data written by preceding steps. ctx Shared pipeline context — modified in-place. config Step configuration parsed from the YAML profile. Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.

#### `plugins::PluginCapabilities getCapabilities() const override`
- Source: `src/ingestion/steps/ner_step.cpp`:190
- Brief: n/a
- Parameters: none

#### `void * getInstance() override`
- Source: `src/ingestion/steps/ner_step.cpp`:193
- Brief: n/a
- Parameters: none

#### `const char * getName() const override`
- Source: `src/ingestion/steps/ner_step.cpp`:188
- Brief: n/a
- Parameters: none

#### `const char * getVersion() const override`
- Source: `src/ingestion/steps/ner_step.cpp`:189
- Brief: n/a
- Parameters: none

#### `bool initialize(const char *) override`
- Source: `src/ingestion/steps/ner_step.cpp`:191
- Brief: n/a
- Parameters:
  - `<unnamed>` (const char *): n/a

#### `void setTextGenerationBackend(std::shared_ptr< ITextGenerationBackend > b) override`
- Source: `src/ingestion/steps/ner_step.cpp`:202
- Brief: Inject backend after construction (used by WorkflowEngine / IngestionManager).
- Parameters:
  - `b` (std::shared_ptr< ITextGenerationBackend >): Input parameter.
- Details: b Input parameter. Calls: std::move().

#### `void shutdown() override`
- Source: `src/ingestion/steps/ner_step.cpp`:192
- Brief: n/a
- Parameters: none

#### `std::vector< std::string > supportedMimeTypes() const override`
- Source: `src/ingestion/steps/ner_step.cpp`:195
- Brief: Returns the MIME types this step can process.
- Parameters: none
- Details: An empty vector means "any MIME type". Used by canHandle() default implementation. Override canHandle() directly for more complex logic.

### themis::ingestion::builtin::ParseArchiveStep

#### `ParseArchiveStep(std::shared_ptr< IFormatExtractor > e)`
- Source: `src/ingestion/steps/format_parse_step.cpp`:239
- Brief: Parse Archive Step.
- Parameters:
  - `e` (std::shared_ptr< IFormatExtractor >): Input parameter.
- Return: Return value.
- Details: e Input parameter. Return value.

#### `void postProcess(ExtractionContext &ctx, FormatExtractResult &result) override`
- Source: `src/ingestion/steps/format_parse_step.cpp`:243
- Brief: Post Process.
- Parameters:
  - `ctx` (ExtractionContext &): n/a
  - `result` (FormatExtractResult &): n/a
- Details: param Input/output parameter. param Input/output parameter. Implements postProcess without additional internal calls.

### themis::ingestion::builtin::ParseAudioStep

#### `ParseAudioStep(std::shared_ptr< IFormatExtractor > e)`
- Source: `src/ingestion/steps/format_parse_step.cpp`:266
- Brief: Parse Audio Step.
- Parameters:
  - `e` (std::shared_ptr< IFormatExtractor >): Input parameter.
- Return: Return value.
- Details: e Input parameter. Return value.

### themis::ingestion::builtin::ParseImageStep

#### `ParseImageStep(std::shared_ptr< IFormatExtractor > e)`
- Source: `src/ingestion/steps/format_parse_step.cpp`:224
- Brief: Parse Image Step.
- Parameters:
  - `e` (std::shared_ptr< IFormatExtractor >): Input parameter.
- Return: Return value.
- Details: e Input parameter. Return value.

### themis::ingestion::builtin::ParseOfficeStep

#### `ParseOfficeStep(std::shared_ptr< IFormatExtractor > e)`
- Source: `src/ingestion/steps/format_parse_step.cpp`:209
- Brief: Parse Office Step.
- Parameters:
  - `e` (std::shared_ptr< IFormatExtractor >): Input parameter.
- Return: Return value.
- Details: e Input parameter. Return value.

### themis::ingestion::builtin::ParsePdfStep

#### `ParsePdfStep(std::shared_ptr< IFormatExtractor > e)`
- Source: `src/ingestion/steps/format_parse_step.cpp`:194
- Brief: Parse Pdf Step.
- Parameters:
  - `e` (std::shared_ptr< IFormatExtractor >): Input parameter.
- Return: Return value.
- Details: e Input parameter. Return value.

### themis::ingestion::builtin::ParseTextStep

#### `Result< void > execute(ExtractionContext &ctx, const StepConfig &cfg) override`
- Source: `src/ingestion/steps/parse_text_step.cpp`:37
- Brief: Execute the step, enriching ctx in-place.
- Parameters:
  - `ctx` (ExtractionContext &): Shared pipeline context — modified in-place.
  - `config` (const StepConfig &): Step configuration parsed from the YAML profile.
- Return: Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.
- Details: The step reads any fields it needs from ctx and appends results to the appropriate collections (e.g. ctx.entities, ctx.chunks). It must not clear or overwrite data written by preceding steps. ctx Shared pipeline context — modified in-place. config Step configuration parsed from the YAML profile. Result<void> — success, or an error with an ErrorCode from the ERR_WORKFLOW_* range.

#### `plugins::PluginCapabilities getCapabilities() const override`
- Source: `src/ingestion/steps/parse_text_step.cpp`:29
- Brief: n/a
- Parameters: none

#### `void * getInstance() override`
- Source: `src/ingestion/steps/parse_text_step.cpp`:32
- Brief: n/a
- Parameters: none

#### `const char * getName() const override`
- Source: `src/ingestion/steps/parse_text_step.cpp`:27
- Brief: n/a
- Parameters: none

#### `const char * getVersion() const override`
- Source: `src/ingestion/steps/parse_text_step.cpp`:28
- Brief: n/a
- Parameters: none

#### `bool initialize(const char *) override`
- Source: `src/ingestion/steps/parse_text_step.cpp`:30
- Brief: n/a
- Parameters:
  - `<unnamed>` (const char *): n/a

#### `void shutdown() override`
- Source: `src/ingestion/steps/parse_text_step.cpp`:31
- Brief: n/a
- Parameters: none

#### `std::vector< std::string > supportedMimeTypes() const override`
- Source: `src/ingestion/steps/parse_text_step.cpp`:35
- Brief: Returns the MIME types this step can process.
- Parameters: none
- Details: An empty vector means "any MIME type". Used by canHandle() default implementation. Override canHandle() directly for more complex logic.

### themis::ingestion::test

#### `TEST(LegalDomainTests, DS01_WriteDocumentStoresEntitySet)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:109
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (DS01_WriteDocumentStoresEntitySet): n/a

#### `TEST(LegalDomainTests, DS02_DocumentCountIncrements)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:127
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (DS02_DocumentCountIncrements): n/a

#### `TEST(LegalDomainTests, DS03_DuplicateSourceIdTriggersUpdate)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:138
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (DS03_DuplicateSourceIdTriggersUpdate): n/a

#### `TEST(LegalDomainTests, DS04_NullStoreThrows)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:151
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (DS04_NullStoreThrows): n/a

#### `TEST(LegalDomainTests, DS05_SinkBundleWriteAllRoutesToAdapter)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:155
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (DS05_SinkBundleWriteAllRoutesToAdapter): n/a

#### `TEST(LegalDomainTests, ExtractParagraphsCapturesLastAndMultilineAbsatz)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:584
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (ExtractParagraphsCapturesLastAndMultilineAbsatz): n/a

#### `TEST(LegalDomainTests, GS01_GraphStoreSinkAdapterPersistsNodesAndEdges)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:168
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (GS01_GraphStoreSinkAdapterPersistsNodesAndEdges): n/a

#### `TEST(LegalDomainTests, LD01_GesetzParserExtractsParagraphs)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:556
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (LD01_GesetzParserExtractsParagraphs): n/a

#### `TEST(LegalDomainTests, LD02_ExtractParagraphsReturnsParagraphNodes)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:574
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (LD02_ExtractParagraphsReturnsParagraphNodes): n/a

#### `TEST(LegalDomainTests, LD03_ToEntitiesProducesCanonicalIds)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:601
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (LD03_ToEntitiesProducesCanonicalIds): n/a

#### `TEST(LegalDomainTests, LD04_ParseEmptyTextReturnsError)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:616
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (LD04_ParseEmptyTextReturnsError): n/a

#### `TEST(LegalDomainTests, LD05_ExtractFindsDMYDate)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:626
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (LD05_ExtractFindsDMYDate): n/a

#### `TEST(LegalDomainTests, LD06_NormaliseDateGermanMonthName)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:635
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (LD06_NormaliseDateGermanMonthName): n/a

#### `TEST(LegalDomainTests, LD07_MergeGivesMetadataPrecedence)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:641
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (LD07_MergeGivesMetadataPrecedence): n/a

#### `TEST(LegalDomainTests, LD08_LookupBuiltinAuthority)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:656
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (LD08_LookupBuiltinAuthority): n/a

#### `TEST(LegalDomainTests, LD09_AddMappingAndFallback)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:663
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (LD09_AddMappingAndFallback): n/a

#### `TEST(LegalDomainTests, LD10_BescheidExtractorFindsFields)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:696
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (LD10_BescheidExtractorFindsFields): n/a

#### `TEST(LegalDomainTests, LD11_BescheidToEntityHasCanonicalId)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:705
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (LD11_BescheidToEntityHasCanonicalId): n/a

#### `TEST(LegalDomainTests, LD12_LinkDocumentsCreatesCitesEdge)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:734
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (LD12_LinkDocumentsCreatesCitesEdge): n/a

#### `TEST(LegalDomainTests, LD13_LinkDocumentBatchAggregates)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:749
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (LD13_LinkDocumentBatchAggregates): n/a

#### `TEST(LegalDomainTests, LD14_ExportJsonLdHasContextAndGraph)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:798
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (LD14_ExportJsonLdHasContextAndGraph): n/a

#### `TEST(LegalDomainTests, LD15_ExportRdfTurtleStartsWithBase)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:809
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (LD15_ExportRdfTurtleStartsWithBase): n/a

#### `TEST(LegalDomainTests, OwnedVectorManagerRejectsLegacyAdoptionAndOwnershipDowngrade)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:426
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (OwnedVectorManagerRejectsLegacyAdoptionAndOwnershipDowngrade): n/a

#### `TEST(LegalDomainTests, SamePrimaryKeyRejectsDifferentOwnerWithoutPartialOverwrite)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:316
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (SamePrimaryKeyRejectsDifferentOwnerWithoutPartialOverwrite): n/a

#### `TEST(LegalDomainTests, SourceWriteFailureReportsCommittedVectorInSinkCache)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:268
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (SourceWriteFailureReportsCommittedVectorInSinkCache): n/a

#### `TEST(LegalDomainTests, VS01_VectorIndexSinkAdapterPersistsVectors)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:195
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (VS01_VectorIndexSinkAdapterPersistsVectors): n/a

#### `TEST(LegalDomainTests, VectorSinkRejectsMissingOwnerBeforeAnyWrite)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:240
- Brief: n/a
- Parameters:
  - `<unnamed>` (LegalDomainTests): n/a
  - `<unnamed>` (VectorSinkRejectsMissingOwnerBeforeAnyWrite): n/a

#### `ExtractionContext makeCtx(const std::string &path, const std::vector< std::pair< std::string, EntityType > > &entities_id_type)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:718
- Brief: n/a
- Parameters:
  - `path` (const std::string &): n/a
  - `entities_id_type` (const std::vector< std::pair< std::string, EntityType > > &): n/a

#### `BaseEntitySet makeEntitySet(const std::string &file_id="abc123")`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:77
- Brief: Build a minimal BaseEntitySet for sink tests.
- Parameters:
  - `file_id` (const std::string &): n/a

#### `BaseEntitySet makeExportSet()`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:770
- Brief: n/a
- Parameters: none

#### `std::string makeTempDbPath(const std::string &stem)`
- Source: `tests/ingestion/test_ingestion_legal_domain.cpp`:69
- Brief: n/a
- Parameters:
  - `stem` (const std::string &): n/a
