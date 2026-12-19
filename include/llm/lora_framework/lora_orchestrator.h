/**
 * @file lora_orchestrator.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include "llm/lora_framework/lora_storage_service.h"
#include "llm/lora_framework/lora_training_service.h"
#include "llm/lora_framework/lora_training_backend.h"
#include "llm/lora_framework/lora_provenance.h"
#include "llm/lora_framework/adapter_provenance.h"
#include "llm/lora_framework/training_snapshot.h"
#include "llm/lora_framework/adapter_consistency_checker.h"
#include "llm/multi_lora_manager.h"
#include "llm/decision_record_yaml_processor.h"
#include "themis/llm/lora_orchestrator_interface.h"
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <optional>
#include <functional>
#include <nlohmann/json.hpp>

namespace themis {
namespace llm {
namespace lora {

class AdapterBlobStore;
using json = nlohmann::json;

/**
 * @brief CRUD + lifecycle orchestrator for LoRA/AdaLoRA adapters.
 *
 * Training: createAdapter()/updateAdapter() submit real fine-tuning jobs to an
 * injected ILoRATrainingBackend. A job is reported Completed only after the
 * backend produced a trained artifact that was validated and published to the
 * versioned artifact store:
 *
 *   <training.artifact_root>/<adapter_id>/<version>/
 *       adapter_model.safetensors   distribution format (safetensors, no pickle)
 *       adapter_config.json         PEFT plain-LoRA config
 *       adapter.gguf                serving format (llama.cpp LoRA adapter)
 *       adapter.manifest.json       convenience copy of the embedded metadata
 *
 * Source of truth for adapter metadata is the `themis.*` key set embedded in
 * the safetensors `__metadata__` header and in the GGUF KV store; the manifest
 * is informational only. Adapters are never merged into base-model weights;
 * they are registered for dynamic (hot) loading via the adapter registrar
 * (default: MultiLoRAManager::loadLoRA by path).
 *
 * Thread-safety: all public methods are thread-safe. Async jobs run on worker
 * threads owned by the orchestrator (at most Config::max_concurrent_jobs);
 * the destructor cancels running jobs and joins the workers.
 */
class LoRAOrchestrator {
public:
    struct LoRACanaryPolicy {
        size_t min_requests = 100;
        double max_error_rate = 0.01;
        double max_relative_p99_regression = 0.05;
        double max_nll_regression = 0.0;
    };

    struct LoRACanaryObservation {
        size_t request_count = 0;
        size_t error_count = 0;
        double p99_latency_ms = 0.0;
        double golden_eval_nll = 0.0;
    };

    struct LoRACanaryDecision {
        bool promote = false;
        std::string reason;
        double observed_error_rate = 0.0;
        double latency_regression = 0.0;
        double nll_regression = 0.0;
    };

    enum class JobStatus {
        Pending,
        Running,
        Completed,
        Failed,
        Cancelled
    };
    
    enum class JobType {
        Training,
        Loading,
        Unloading,
        Versioning,
        Deployment
    };

    /**
     * @brief Validate mandatory quality evidence before adapter publication.
     * @param request Training policy, including whether improvement is required.
     * @param result Measured train/holdout metrics from the backend.
     * @return Empty string when releasable, otherwise the release-gate reason.
     * @note This gate is intentionally backend-independent. NaN, missing sample
     *       counts, inconsistent perplexity, and non-improving holdout loss are
     *       rejected before artifact storage or registry publication.
     */
    [[nodiscard]] static std::string trainingReleaseMetricError(
        const TrainingJobRequest& request,
        const TrainingJobResult& result,
        std::optional<double> incumbent_eval_loss = std::nullopt);

    /**
     * @brief Decide whether a candidate LoRA can replace its live incumbent.
     * @param candidate Bounded candidate traffic observations.
     * @param incumbent Incumbent observations from the same canary window.
     * @param policy Minimum volume and maximum error/latency/NLL regressions.
     * @return Promotion decision with explicit fail-closed reason and drift values.
     */
    [[nodiscard]] static LoRACanaryDecision evaluateLoRACanary(
        const LoRACanaryObservation& candidate,
        const LoRACanaryObservation& incumbent,
        const LoRACanaryPolicy& policy);

    /**
     * @brief Atomically promote a candidate version or restore the incumbent.
     * @param adapter_id Adapter runtime slot.
     * @param candidate_version Stored GGUF version to evaluate.
     * @param candidate Bounded candidate canary observations.
     * @param incumbent Incumbent observations from the same traffic window.
     * @param policy Canary release thresholds.
     * @return Gate decision; false with a failed rollback reason is fail-closed.
     * @note Promotion and rollback use the configured adapter registrar and
     *       emit CanaryPromoted/CanaryRolledBack audit events.
     */
    [[nodiscard]] LoRACanaryDecision promoteCanary(
        const std::string& adapter_id,
        const std::string& candidate_version,
        const LoRACanaryObservation& candidate,
        const LoRACanaryObservation& incumbent,
        const LoRACanaryPolicy& policy);
    
    struct JobInfo {
        std::string job_id;
        JobType type;
        JobStatus status;
        std::string adapter_id;
        float progress = 0.0f;  // 0.0 to 1.0
        std::chrono::system_clock::time_point started_at;
        std::chrono::system_clock::time_point updated_at;
        std::string error_message;
        json metadata;
        
        /**
         * @brief To JSON.
         * @return Return value.
         */
        json toJSON() const;
    };
    
    enum class EventType {
        AdapterLoaded,
        AdapterUnloaded,
        TrainingStarted,
        TrainingCompleted,
        TrainingFailed,
        VersionCreated,
        AdapterDeleted,
        JobQueued,
        JobStarted,
        JobCompleted,
        JobFailed,
        CanaryPromoted,
        CanaryRolledBack
    };
    
    using EventCallback = std::function<void(EventType, const std::string&, const json&)>;

    /**
     * @brief Registers a published GGUF adapter for dynamic loading.
     * @param adapter_id Adapter identifier.
     * @param gguf_path Path of the published GGUF adapter in the artifact store.
     * @param adapter_metadata Embedded `themis.*` metadata plus artifact digests.
     * @param[out] error Reason on failure.
     * @return True if the adapter is now loadable/loaded at runtime.
     */
    using AdapterRegistrar = std::function<bool(const std::string& adapter_id,
                                                const std::string& gguf_path,
                                                const json& adapter_metadata,
                                                std::string& error)>;

    /**
     * @brief Publishes prepared adapter metadata into the authoritative owner Raft group.
     * @param adapter_id Logical adapter ID.
     * @param version Stored artifact version identifier.
     * @param artifact_metadata Verified `themis.*`, CAS and provenance metadata.
     * @param[out] error Explicit publication failure reason.
     * @return True only after durable owner commit/apply evidence is available.
     */
    using AdapterOwnerPublisher = std::function<bool(
        const std::string& adapter_id,
        const std::string& version,
        const json& artifact_metadata,
        std::string& request_id,
        std::string& error)>;

    /**
     * @brief Completes the owner activation round after local runtime loading.
     * @return True only after all configured owner-voter receipts are accepted
     *         and the adapter version is ACTIVE.
     */
    using AdapterOwnerActivator = std::function<bool(
        const std::string& adapter_id,
        const std::string& version,
        const json& artifact_metadata,
        const std::string& request_id,
        std::string& error)>;

    /**
     * @brief Converts a safetensors PEFT package directory into a GGUF adapter
     *        and embeds the given `themis.*` metadata in the GGUF KV store.
     *
     * A host may bind this to
     * PeftSubprocessTrainingBackend::convertSafetensorsToGguf. On success the
     * result has success=true and gguf_adapter_path set. No server wiring is
     * provided by this interface.
     */
    using AdapterConverter = std::function<TrainingJobResult(const std::string& peft_dir,
                                                             const json& themis_metadata,
                                                             const std::string& output_gguf)>;

    /// @brief Defaults applied to every TrainingJobRequest built by the orchestrator.
    struct TrainingDefaults {
        std::string base_model;              ///< HF model id or local HF dir used for training.
        std::string base_model_gguf;         ///< GGUF base model the adapters must match when served.
        std::string base_model_gguf_sha256;  ///< Optional SHA-256 of the base GGUF (compatibility check).
        std::string work_root = "data/lora_training";     ///< Job-private scratch directories.
        std::string artifact_root = "data/lora_artifacts"; ///< Versioned artifact store root.
        std::string cas_root = "data/lora_adapter_cas";    ///< Immutable adapter CAS root.
        std::optional<TrainingSnapshotFingerprint> golden_evaluation_snapshot;
        AdapterTrainingMethod method = AdapterTrainingMethod::AdaLoRA;
        AdaLoRAScheduleParams adalora;       ///< AdaLoRA budget schedule.
        double holdout_fraction = 0.1;       ///< (0, 0.5]
        bool require_improvement = true;     ///< Fail if adapter eval loss >= baseline.
        double min_eval_loss_improvement = 0.0; ///< Minimum absolute holdout CE gain.
        double max_slice_regression = 0.0;      ///< Maximum allowed golden-slice NLL regression.
        bool require_incumbent_improvement = true; ///< Require rolling jobs to beat current adapter.
        bool require_golden_evaluation = false;    ///< Require separate domain golden evaluation.
        std::uint64_t seed = 42;
    };

    /// @brief Outcome of importAdapterPackage().
    struct ImportResult {
        bool success = false;      ///< Package validated, converted, stored.
        std::string error;         ///< Non-empty iff !success.
        std::string version;       ///< Assigned local version.
        bool registered = false;   ///< Registered for dynamic loading.
        std::string registration_error;
    };

    /// @brief Target of regenerateAdapter(): same training data, different base LLM.
    struct RegenerationTarget {
        std::string adapter_id;              ///< New adapter id ([A-Za-z0-9_.-]+).
        std::string base_model;              ///< HF model id / local HF dir of the new base.
        std::string base_model_gguf;         ///< GGUF base model the new adapter is served on.
        std::string base_model_gguf_sha256;  ///< Optional SHA-256 of that GGUF.
    };

    struct Config {
        // Adapter manager config
        MultiLoRAManager::Config adapter_config;
        
        // Storage config
        LoRAStorageService::Config storage_config;
        
        // Training config
        LoRATrainingService::Config training_config;
        
        // Orchestration settings
        int max_concurrent_jobs = 3;
        bool enable_job_queue = true;
        bool enable_auto_versioning = true;
        bool enable_health_monitoring = true;
        std::chrono::seconds health_check_interval{60};
        
        // Integration with existing managers
        bool use_multi_lora_manager = true;  // Use advanced features when available

        /// Defaults for real training jobs (see TrainingDefaults).
        TrainingDefaults training;
    };
    
    /**
     * @brief Lo RAOrchestrator.
     * @param[in] config Input parameter.
     * @return Return value.
     */
    explicit LoRAOrchestrator(const Config& config);
    /**
     * @brief Lo RAOrchestrator.
     * @return Return value.
     */
    explicit LoRAOrchestrator();
    ~LoRAOrchestrator();
    
    // Disable copy
    LoRAOrchestrator(const LoRAOrchestrator&) = delete;
    LoRAOrchestrator& operator=(const LoRAOrchestrator&) = delete;

    /// @brief Construction-time configuration (immutable after construction).
    [[nodiscard]] const Config& getConfig() const noexcept;
    
    // ═══════════════════════════════════════════════════════════
    // Training backend & dynamic-loading integration
    // ═══════════════════════════════════════════════════════════

    /**
     * @brief Inject the differentiable training backend (e.g. PEFT subprocess).
     * @param backend Backend; nullptr detaches it (new training jobs then fail
     *        with "no training backend configured").
     */
    void setTrainingBackend(std::shared_ptr<ILoRATrainingBackend> backend);

    /**
     * @brief Inject the authoritative CAS instance used by training and serving.
     * @param store Non-null shared store. A null store detaches injection and
     *        lets the orchestrator create one lazily from training.cas_root.
     * @note The injected instance must own the configured training CAS root and
     *       outlive all concurrent jobs. One instance serializes quota accounting.
     */
    void setAdapterBlobStore(std::shared_ptr<AdapterBlobStore> store);

    /**
     * @brief Inject the registrar used to make published adapters loadable.
     * @note Overrides the registrar installed by setMultiLoRAManager().
     */
    void setAdapterRegistrar(AdapterRegistrar registrar);

    /**
     * @brief Install the optional authoritative Raft owner publisher.
     * @param publisher Null detaches publication. When present, completed
     *        training jobs require a successful owner publish.
     */
    void setAdapterOwnerPublisher(AdapterOwnerPublisher publisher);

    /**
     * @brief Install the owner activation callback paired with the publisher.
     * @note Required when an owner publisher is configured.
     */
    void setAdapterOwnerActivator(AdapterOwnerActivator activator);

    /**
     * @brief Register one replicated serving artifact from verified local CAS.
     * @param adapter_id Logical adapter identifier from the verified manifest.
     * @param version Immutable consumer version from the manifest projection.
     * @param manifest Strict replicated manifest payload.
     * @param gguf_path Existing verified GGUF CAS file on this consumer.
     * @param[out] error Explicit rejection or runtime registrar failure reason.
     * @return True only after runtime registration and local version recording.
     * @throws std::invalid_argument for malformed identity or manifest fields.
     * @note No fallback model or synthesized loaded state is permitted.
     */
    [[nodiscard]] bool registerReplicatedAdapter(
        const std::string& adapter_id,
        uint64_t version,
        const json& manifest,
        const std::string& gguf_path,
        std::string& error);

    /**
     * @brief Admit a previously staged replicated adapter after Raft ACTIVE.
     * @param adapter_id Replicated adapter identifier.
     * @param[out] error Explicit admission failure.
     * @return True only after the live manager and local registry are admitted.
     */
    [[nodiscard]] bool admitReplicatedAdapter(
        const std::string& adapter_id,
        std::string& error);

    /**
     * @brief Roll back a staged replicated adapter after activation failure.
     * @return True when staged runtime and registry state are discarded.
     */
    [[nodiscard]] bool rollbackReplicatedAdapter(
        const std::string& adapter_id,
        std::string& error);

    /**
     * @brief Attach a MultiLoRAManager and install the replicated registrar.
     * @note Identical paths/models are no-ops; changed artifacts unload first.
     */
    void setMultiLoRAManager(std::shared_ptr<MultiLoRAManager> manager);

    /// @brief Inject the safetensors→GGUF converter used by importAdapterPackage().
    void setAdapterConverter(AdapterConverter converter);

    // ═══════════════════════════════════════════════════════════
    // Training-data snapshot provenance & adapter signing (WP H)
    // ═══════════════════════════════════════════════════════════

    /**
     * @brief Inject the tenant-bound MVCC snapshot reader used by createAdapterFromSnapshot().
     *        A job retains its original reader for verification and pin release
     *        even if the configured reader is subsequently replaced.
     */
    void setTrainingSnapshotReader(std::shared_ptr<TrainingSnapshotReader> reader);

    /**
     * @brief Inject the signer for newly trained adapters.
     *
     * When set, every trained adapter's safetensors `__metadata__` is signed
     * (`themis.provenance.*`) after training and the GGUF is regenerated from
     * the signed package via the AdapterConverter (required then).
     */
    void setAdapterSigner(std::shared_ptr<AdapterProvenanceSigner> signer);

    /**
     * @brief Inject the provenance verifier used on import, regeneration and
     *        (via MultiLoRAManager::setAdapterMetadataVerifier) GGUF hot-load.
     */
    void setAdapterProvenanceVerifier(std::shared_ptr<AdapterProvenanceVerifier> verifier);

    /**
     * @brief Set the signature policy.
     *
     * Defaults (fail closed): require_signed_imports, require_signed_hot_load
     * and require_signed_training are all true, so a deployment must wire an
     * AdapterSignaturePolicy-conformant signer (training) and verifier
     * (import / hot-load) or explicitly relax the policy.  A present but
     * invalid signature is always rejected regardless of the flags.
     */
    void setAdapterSignaturePolicy(const AdapterSignaturePolicy& policy);

    /// @brief Current signature policy.
    [[nodiscard]] AdapterSignaturePolicy getAdapterSignaturePolicy() const;

    /**
     * @brief Train a new adapter on a tenant-scoped MVCC snapshot.
     * The caller must authorize the tenant and adapter operation separately;
     * the adapter registry itself is not tenant-scoped.
     *
     * Captures one HLC snapshot with a durable GC retention pin, reads all
     * records at that timestamp, and trains on them. A missing or in-memory
     * pin rejects the job.
     * The resulting adapter carries `themis.training.snapshot.*` metadata;
     * before signing, the snapshot is re-read and the job fails if the Merkle
     * root changed.  The pin lease id is recorded in the job / adapter
     * metadata as `snapshot_lease_id` (not signed).
     * If cleanup after failure or cancellation cannot release its pin, the
     * terminal job metadata contains `snapshot_unreleased_lease_id` for follow-up.
     *
     * @param adapter_id Adapter id.
     * @param tenant_id Explicit authorized tenant, matching the configured reader.
     * @param collection Dataset collection (identifier syntax).
     * @param limit      Maximum records (1..LoRADatasetLoader::kMaxSamples).
     * @param hyperparameters Optional training overrides.
     * @param async Whether to run the admitted job asynchronously.
     * @return Job id (Failed immediately on capture, pin or validation errors).
     */
    std::string createAdapterFromSnapshot(
        const std::string& adapter_id,
        const std::string& tenant_id,
        const std::string& collection,
        std::size_t limit,
        const std::optional<LoRAHyperparameters>& hyperparameters = std::nullopt,
        bool async = false);

    /**
     * @brief Always rejects until a tenant-scoped adapter registry exists.
     *
     * @param source_adapter_id Adapter whose snapshot is reused.
     * @param target            New adapter id and base model.
     * @param hyperparameters   Optional training overrides.
     * @param async             Whether to run the admitted job asynchronously.
     * @return Job id.
     */
    std::string regenerateAdapter(
        const std::string& source_adapter_id,
        const RegenerationTarget& target,
        const std::optional<LoRAHyperparameters>& hyperparameters = std::nullopt,
        bool async = false);

    /**
     * @brief Release a training-snapshot retention pin (ends reproducibility
     *        guarantees for adapters referencing it once GC runs).
     * @param lease_id Reader-generated lease for the configured reader's tenant.
     * @return true only if the matching lease was released (durably for a
     *         persistent registry); false for missing, foreign, legacy/unmarked
     *         pins or a release failure.
     * @note This is not authorization. The caller must be authorized separately;
     *       legacy pins need separate privileged registry cleanup.
     */
    bool releaseSnapshotPin(const std::string& lease_id);

    // ═══════════════════════════════════════════════════════════
    // CREATE Operations
    // ═══════════════════════════════════════════════════════════

    /**
     * @brief Submit a real fine-tuning job for a new adapter version.
     * @param adapter_id Adapter id ([A-Za-z0-9_.-]+, not "." / "..").
     * @param training_data At least two input/output samples.
     *        training_data.dataset_name is recorded as themis.training.dataset_id.
     * @param hyperparameters Optional overrides (default LoRAHyperparameters).
     * @param async true: enqueue and return immediately (job Pending/Running);
     *        false: run in the calling thread and return after completion.
     * @return Job id. Without a training backend the job is Failed with error
     *         "no training backend configured" and no adapter is registered.
     *         A job is Completed only after a trained artifact was published.
     */
    std::string createAdapter(
        const std::string& adapter_id,
        const TrainingData& training_data,
        const std::optional<LoRAHyperparameters>& hyperparameters = std::nullopt,
        bool async = false
    );

    /// @brief Concatenate @p datasets and call createAdapter().
    std::string createAdapterBatch(
        const std::string& adapter_id,
        const std::vector<TrainingData>& datasets,
        const std::optional<LoRAHyperparameters>& hyperparameters = std::nullopt,
        bool async = false
    );

    /**
     * @brief Import an externally trained adapter distributed as safetensors package.
     *
     * Delegates to importAdapterPackage(); @p metadata.description is recorded.
     * @return True on successful validation, conversion and storage.
     */
    bool importAdapter(
        const std::string& adapter_id,
        const std::string& source_path,
        const AdapterMetadata& metadata
    );

    /**
     * @brief Validate, convert, store and register a distributable adapter package.
     *
     * Steps: reject pickle checkpoints (.bin/.pt/.pth/.pkl/.pickle/.ckpt);
     * natively validate the safetensors header; require `themis.adapter.id`
     * == @p adapter_id, `themis.adapter.sha256_tensors` == SHA-256 of the
     * tensor data region, and base-model identity compatible with
     * Config::training (base_model / base_model_gguf file name / sha256);
     * verify the `themis.provenance.*` signature over the canonical metadata
     * (AdapterSignaturePolicy::require_signed_imports; a present but invalid
     * signature is always rejected) and, when present, the structural
     * validity of `themis.training.snapshot.*`;
     * convert to GGUF via the injected converter; store safetensors + GGUF in
     * a new version directory; register for dynamic loading.
     * @param adapter_id Target adapter id.
     * @param source_path Package directory or its adapter_model.safetensors.
     */
    [[nodiscard]] ImportResult importAdapterPackage(const std::string& adapter_id,
                                                    const std::string& source_path);
    
    /**
     * @brief ═══════════════════════════════════════════════════════════ READ Operations ═══════════════════════════════════════════════════════════
     * @param[in] adapter_id Identifier of the adapter.
     * @return Return value.
     */
    
    std::optional<AdapterInfo> getAdapter(const std::string& adapter_id) const;
    
    std::vector<AdapterInfo> listAdapters(const std::optional<std::string>& filter = std::nullopt) const;
    
    /**
     * @brief Exists.
     * @param[in] adapter_id Identifier of the adapter.
     * @return True when the operation succeeds.
     */
    bool exists(const std::string& adapter_id) const;
    
    /**
     * @brief Is Loaded.
     * @param[in] adapter_id Identifier of the adapter.
     * @return True when the operation succeeds.
     */
    bool isLoaded(const std::string& adapter_id) const;
    
    /**
     * @brief Get Versions.
     * @param[in] adapter_id Identifier of the adapter.
     * @return Return value.
     */
    std::vector<std::string> getVersions(const std::string& adapter_id) const;
    
    /**
     * @brief Get Current Version.
     * @param[in] adapter_id Identifier of the adapter.
     * @return Return value.
     */
    std::string getCurrentVersion(const std::string& adapter_id) const;
    
    /**
     * @brief Search Adapters.
     * @param[in] criteria Input parameter.
     * @return Return value.
     */
    std::vector<AdapterInfo> searchAdapters(const json& criteria) const;
    
    // ═══════════════════════════════════════════════════════════
    // UPDATE Operations
    // ═══════════════════════════════════════════════════════════

    /**
     * @brief Train a new version of @p adapter_id on @p training_data.
     * @param adapter_id Adapter identifier.
     * @param training_data Training samples.
     * @param incremental Warm-start request. The current backend contract
     *        cannot satisfy it, so true produces a failed job.
     * @param async Queue instead of running the job on the calling thread.
     * @return Job id. Non-incremental updates train from the configured base
     *         model and use the same validation and publication as createAdapter().
     */
    std::string updateAdapter(
        const std::string& adapter_id,
        const TrainingData& training_data,
        bool incremental = true,
        bool async = false
    );
    
    /**
     * @brief Update Metadata.
     * @param[in] adapter_id Identifier of the adapter.
     * @param[in] metadata Input parameter.
     * @return True when the operation succeeds.
     */
    bool updateMetadata(const std::string& adapter_id, const AdapterMetadata& metadata);
    
    std::string createVersion(const std::string& adapter_id, const std::string& description = "");
    
    /**
     * @brief Switch Version.
     * @param[in] adapter_id Identifier of the adapter.
     * @param[in] version Input parameter.
     * @return True when the operation succeeds.
     */
    bool switchVersion(const std::string& adapter_id, const std::string& version);
    
    /**
     * @brief Rollback.
     * @param[in] adapter_id Identifier of the adapter.
     * @return True when the operation succeeds.
     */
    bool rollback(const std::string& adapter_id);
    
    // ═══════════════════════════════════════════════════════════
    // DELETE Operations
    // ═══════════════════════════════════════════════════════════
    
    /**
     * @brief Delete an adapter after its runtime slot is safely unloaded.
     * @param adapter_id Registered adapter identifier.
     * @param delete_all_versions Retained registry compatibility flag; runtime
     *        deletion is still fail-closed when a slot cannot be unloaded.
     * @return false for unknown adapters or runtime unload rejection.
     * @note This does not delete stored artifact files or external CAS blobs.
     */
    [[nodiscard]] bool deleteAdapter(
        const std::string& adapter_id, bool delete_all_versions = false);
    
    /**
     * @brief Delete Version.
     * @param[in] adapter_id Identifier of the adapter.
     * @param[in] version Input parameter.
     * @return True when the operation succeeds.
     */
    /**
     * @brief Delete a registered version when it is not the protected runtime slot.
     * @param adapter_id Registered adapter identifier.
     * @param version Version identifier to remove.
     * @return false for unknown IDs/versions or if the current runtime slot
     *         refuses normal unload.
     * @note Stored artifact files and CAS blobs are retained; deletion removes
     *       only orchestrator registry state and a runtime slot for the current version.
     */
    [[nodiscard]] bool deleteVersion(
        const std::string& adapter_id, const std::string& version);
    
    /**
     * @brief Unload an adapter from the registry and configured runtime manager.
     * @param adapter_id Registered adapter identifier.
     * @param force Permit forced removal of a runtime-pinned adapter.
     * @return false for unknown adapters or runtime unload rejection; true only
     *         after the runtime slot (when present) and registry state are cleared.
     * @note Loading or unloading active in-flight context bindings is externally
     *       serialized. This method does not detach native inference contexts.
     */
    [[nodiscard]] bool unloadAdapter(const std::string& adapter_id, bool force = false);
    
    // ═══════════════════════════════════════════════════════════
    // Orchestration & Job Management
    // ═══════════════════════════════════════════════════════════
    
    /**
     * @brief Load a stored adapter through the configured runtime registrar.
     * @param adapter_id Registered adapter identifier with stored GGUF metadata.
     * @param async Reserved loading-hint; loading is currently synchronous and
     *        returns a terminal job after registrar completion.
     * @return Loading job id, or an empty string for an unknown or unregistrable adapter.
     * @throws No exceptions for unknown/missing runtime state; registrar and
     *         file failures are returned in a Failed job.
     * @note The adapter is marked loaded only after registrar success. No
     *       synthetic loaded state or fallback registration is created.
     */
    [[nodiscard]] std::string loadAdapter(const std::string& adapter_id, bool async = false);
    
    /**
     * @brief Get Job.
     * @param[in] job_id Identifier of the job.
     * @return Return value.
     */
    std::optional<JobInfo> getJob(const std::string& job_id) const;
    
    std::vector<JobInfo> listJobs(const std::optional<JobStatus>& status = std::nullopt) const;
    
    /**
     * @brief Request cooperative cancellation of a training job.
     * @param[in] job_id Identifier of the job.
     * @return True if cancellation was requested. Pending jobs become
     *         Cancelled when a worker processes them; running jobs become
     *         Cancelled after the backend stops and pin cleanup completes.
     *         Returns false for unknown, terminal, unsupported, or already
     *         publishing jobs. Publication cannot be interrupted.
     */
    bool cancelJob(const std::string& job_id);

    /**
     * @brief Block until the job reaches Completed/Failed/Cancelled.
     * @param timeout_seconds 0 = wait without timeout.
     * @return Latest job state (may still be non-terminal after a timeout);
     *         status Failed with "Job not found" for unknown ids.
     * @throws std::invalid_argument if timeout_seconds is negative.
     * @throws std::logic_error for a non-terminal job without a managed worker.
     */
    JobInfo waitForJob(const std::string& job_id, int timeout_seconds = 0);
    
    /**
     * @brief Register Event Callback.
     * @param[in] callback Input parameter.
     */
    void registerEventCallback(EventCallback callback);
    
    /**
     * @brief ═══════════════════════════════════════════════════════════ Health & Statistics ═══════════════════════════════════════════════════════════
     * @return Return value.
     */
    
    json getStats() const;
    
    /**
     * @brief Get Health.
     * @return Return value.
     */
    json getHealth() const;
    
    /**
     * @brief Get Memory Usage.
     * @return Return value.
     */
    json getMemoryUsage() const;
    
    /**
     * @brief Health Check.
     * @return True when the operation succeeds.
     */
    bool healthCheck() const;
    
    /**
     * @brief Clear Cache.
     */
    void clearCache();
    
    /**
     * @brief ═══════════════════════════════════════════════════════════ Advanced Integration (with existing managers) ═══════════════════════════════════════════════════════════
     * @return Pointer to the result.
     */
    
    MultiLoRAManager* getMultiLoRAManager();
    
    /**
     * @brief Enable Advanced Features.
     * @param[in] enable Input parameter.
     */
    void enableAdvancedFeatures(bool enable);
    
    /**
     * @brief ═══════════════════════════════════════════════════════════ Component Access (for cross-shard sync) ═══════════════════════════════════════════════════════════
     * @return Return value.
     */
    
    std::shared_ptr<LoRAStorageService> getStorageService() const;
    
    /**
     * @brief Get Consistency Checker.
     * @return Return value.
     */
    std::shared_ptr<AdapterConsistencyChecker> getConsistencyChecker() const;

    /**
     * @brief ═══════════════════════════════════════════════════════════ Provenance, Snapshots, and Audit Log ═══════════════════════════════════════════════════════════
     * @param[in] adapter_id Identifier of the adapter.
     * @param[in] record Input parameter.
     * @return True when the operation succeeds.
     */

    bool attachProvenance(const std::string& adapter_id,
                          const LoRAProvenanceRecord& record);

    /**
     * @brief Get Provenance Record.
     * @param[in] adapter_id Identifier of the adapter.
     * @return Return value.
     */
    std::optional<LoRAProvenanceRecord> getProvenanceRecord(
        const std::string& adapter_id) const;

    /**
     * @brief Create Adapter Snapshot.
     * @param[in] adapter_id Identifier of the adapter.
     * @param[in] version Input parameter.
     * @param[in] weights_hash Input parameter.
     * @return Return value.
     */
    AdapterSnapshot createAdapterSnapshot(const std::string& adapter_id,
                                          const std::string& version,
                                          const std::string& weights_hash);

    /**
     * @brief List Adapter Snapshots.
     * @param[in] adapter_id Identifier of the adapter.
     * @return Return value.
     */
    std::vector<AdapterSnapshot> listAdapterSnapshots(
        const std::string& adapter_id) const;

    /**
     * @brief Record Inference Audit.
     * @param[in] adapter_id Identifier of the adapter.
     * @param[in] entry Input parameter.
     * @return Return value.
     */
    InferenceAuditEntry recordInferenceAudit(const std::string& adapter_id,
                                              InferenceAuditEntry entry);

    /**
     * @brief Get Inference Audit Log.
     * @param[in] adapter_id Identifier of the adapter.
     * @return Return value.
     */
    std::vector<InferenceAuditEntry> getInferenceAuditLog(
        const std::string& adapter_id) const;

    /**
     * @brief Verify Audit Chain.
     * @param[in] adapter_id Identifier of the adapter.
     * @return True when the operation succeeds.
     */
    bool verifyAuditChain(const std::string& adapter_id) const;

    /**
     * @brief Set Decision Record Processor.
     * @param[in] processor Input parameter.
     */
    void setDecisionRecordProcessor(
        std::shared_ptr<themis::llm::DecisionRecordYamlProcessor> processor);

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

/**
 * @brief JSON-facing adapter for the lightweight LLM factory interface.
 *
 * Keeps heavy LoRA types out of query/server callers while preserving the
 * concrete orchestrator's typed implementation.
 */
class LoRAOrchestratorAdapter final : public ILoRAOrchestrator {
public:
    explicit LoRAOrchestratorAdapter(std::shared_ptr<LoRAOrchestrator> orchestrator);

    std::string createAdapter(
        const std::string& adapter_id,
        const TrainingData& data,
        const LoRAHyperparameters& params,
        bool async) override;
    std::optional<LoRAJobInfo> getJob(const std::string& job_id) override;
    bool isLoaded(const std::string& adapter_id) const override;
    void loadAdapter(const std::string& adapter_id, bool async) override;
    bool verifyAuditChain(const std::string& adapter_id) const override;
    std::optional<json> getAdapter(const std::string& adapter_id) const override;
    std::vector<json> searchAdapters(const json& criteria) const override;
    std::vector<std::string> getVersions(const std::string& adapter_id) const override;
    std::optional<json> getProvenanceRecord(
        const std::string& adapter_id) const override;
    std::vector<json> getInferenceAuditLog(
        const std::string& adapter_id) const override;
    std::vector<json> listAdapterSnapshots(
        const std::string& adapter_id) const override;

private:
    std::shared_ptr<LoRAOrchestrator> orchestrator_;
};

} // namespace lora
} // namespace llm
} // namespace themis

