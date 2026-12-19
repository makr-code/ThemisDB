/**
 * @file lora_orchestrator.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "llm/lora_framework/lora_orchestrator.h"
#include "llm/lora_framework/adapter_blob_store.h"
#include "llm/lora_framework/lora_safetensors_package.h"
#include "llm/lora_framework/adapter_artifact_preparation.h"
#include "llm/lora_framework/lora_dataset_loader.h"
#include "llm/llama_lora_adapter.h"
#include "llm/decision_record_yaml_processor.h"
#include "themis/llm/llm_factory.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <mutex>
#include <shared_mutex>
#include <spdlog/spdlog.h>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace themis {
namespace llm {
namespace lora {

using json = nlohmann::json;
using Clock = std::chrono::system_clock;

namespace {
std::atomic<uint64_t> g_job_counter{0};

DatasetLoadResult snapshotRowsToData(const TrainingSnapshotRead& snap);

std::string validateTrainingReleaseMetrics(
    const TrainingJobRequest& request,
    const TrainingJobResult& result,
    std::optional<double> incumbent_eval_loss) {
    if (!std::isfinite(request.min_eval_loss_improvement) ||
        request.min_eval_loss_improvement < 0.0 ||
        !std::isfinite(request.max_slice_regression) ||
        request.max_slice_regression < 0.0) {
        return "invalid minimum eval-loss improvement policy";
    }
    if (!std::isfinite(result.train_loss) ||
        !std::isfinite(result.eval_loss) ||
        !std::isfinite(result.eval_perplexity) ||
        !std::isfinite(result.baseline_eval_loss) ||
        result.eval_perplexity <= 0.0) {
        return "training reported non-finite or invalid release metrics";
    }
    if (result.train_samples == 0 || result.eval_samples == 0) {
        return "training reported an empty train or holdout evaluation set";
    }
    const double expected_perplexity = std::exp(result.eval_loss);
    const double tolerance = std::max(
        1.0e-6, expected_perplexity * 1.0e-5);
    if (!std::isfinite(expected_perplexity) ||
        std::abs(expected_perplexity - result.eval_perplexity) > tolerance) {
        return "training perplexity is inconsistent with eval_loss";
    }
    if (request.require_golden_evaluation) {
        if (request.evaluation_data.samples.empty() ||
            request.evaluation_dataset_id.empty() ||
            request.evaluation_dataset_version.empty()) {
            return "release requires a versioned domain golden evaluation dataset";
        }
        if (result.evaluation_dataset_id != request.evaluation_dataset_id ||
            result.evaluation_dataset_version !=
                request.evaluation_dataset_version ||
            result.eval_samples != request.evaluation_data.samples.size()) {
            return "training result does not identify the configured golden "
                   "evaluation dataset";
        }
    }
    const double improvement =
        result.baseline_eval_loss - result.eval_loss;
    if (request.require_improvement &&
        (improvement <= request.min_eval_loss_improvement)) {
        return "adapter release gate rejected holdout quality: eval_loss=" +
            std::to_string(result.eval_loss) +
            " baseline_eval_loss=" +
            std::to_string(result.baseline_eval_loss) +
            " required_improvement=" +
            std::to_string(request.min_eval_loss_improvement);
    }
    if (request.require_incumbent_improvement &&
        incumbent_eval_loss.has_value()) {
        if (!std::isfinite(*incumbent_eval_loss)) {
            return "incumbent adapter has invalid eval_loss metric";
        }
        if (result.eval_loss >=
            *incumbent_eval_loss - request.min_eval_loss_improvement) {
            return "adapter release gate rejected incumbent regression: "
                   "eval_loss=" + std::to_string(result.eval_loss) +
                   " incumbent_eval_loss=" +
                   std::to_string(*incumbent_eval_loss) +
                   " required_improvement=" +
                   std::to_string(request.min_eval_loss_improvement);
        }
    }
    if (!result.slice_metrics.is_object()) {
        return "training reported invalid golden slice metrics";
    }
    if (request.require_golden_evaluation && result.slice_metrics.empty()) {
        return "training reported no golden slice metrics";
    }
    for (const auto& [name, metrics] : result.slice_metrics.items()) {
        if (!metrics.is_object() ||
            !metrics.contains("eval_loss") ||
            !metrics.contains("baseline_eval_loss") ||
            !metrics["eval_loss"].is_number() ||
            !metrics["baseline_eval_loss"].is_number()) {
            return "golden slice '" + name + "' has invalid loss metrics";
        }
        const double adapted = metrics["eval_loss"].get<double>();
        const double baseline = metrics["baseline_eval_loss"].get<double>();
        if (!std::isfinite(adapted) || !std::isfinite(baseline) ||
            adapted - baseline > request.max_slice_regression) {
            return "adapter release gate rejected golden slice regression: " +
                name;
        }
    }
    return {};
}

/**
 * @brief Make Job Id.
 * @param[in] prefix Input parameter.
 * @return Return value.
 * @details Calls: std::to_string().
 */
std::string makeJobId(const std::string& prefix) {
    return prefix + "-" + std::to_string(++g_job_counter);
}

/**
 * @brief Make Metadata.
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] version Input parameter.
 * @return Return value.
 * @details Calls: Clock::now().
 */
AdapterMetadata makeMetadata(const std::string& adapter_id, const std::string& version) {
    AdapterMetadata metadata;
    metadata.adapter_id = adapter_id;
    metadata.version = version;
    metadata.base_model = "";
    metadata.description = "";
    metadata.created_at = Clock::now();
    metadata.updated_at = metadata.created_at;
    return metadata;
}

/**
 * @brief Make Adapter Info.
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] version Input parameter.
 * @return Return value.
 * @details Calls: makeMetadata().
 */
AdapterInfo makeAdapterInfo(const std::string& adapter_id, const std::string& version) {
    AdapterInfo info;
    info.adapter_id = adapter_id;
    info.version = version;
    info.base_model = "";
    info.description = "";
    info.is_loaded = false;
    info.is_pinned = false;
    info.metadata = makeMetadata(adapter_id, version);
    return info;
}

namespace fs = std::filesystem;
using JobStatusT = LoRAOrchestrator::JobStatus;

constexpr const char* kStoredSafetensors = "adapter_model.safetensors";
constexpr const char* kStoredAdapterConfig = "adapter_config.json";
constexpr const char* kStoredGguf = "adapter.gguf";
constexpr const char* kStoredManifest = "adapter.manifest.json";

/// Adapter ids become directory names: restrict to a safe charset.
bool isValidAdapterId(const std::string& id) {
    if (id.empty() || id.size() > 128 || id == "." || id == "..") {
        return false;
    }
    return std::all_of(id.begin(), id.end(), [](unsigned char c) {
        return std::isalnum(c) != 0 || c == '_' || c == '.' || c == '-';
    });
}

bool isTerminal(JobStatusT s) {
    return s == JobStatusT::Completed || s == JobStatusT::Failed || s == JobStatusT::Cancelled;
}

std::string toLowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string isoUtcNow() {
    const std::time_t t = Clock::to_time_t(Clock::now());
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    std::ostringstream os;
    os << std::put_time(&tm, "%Y-%m-%dT%H:%M:%SZ");
    return os.str();
}

std::string metaValue(const std::map<std::string, std::string>& m, const std::string& key) {
    const auto it = m.find(key);
    return it == m.end() ? std::string{} : it->second;
}

bool hasGgufMagic(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::array<char, 4> magic{};
    return in.read(magic.data(), 4) && magic[0] == 'G' && magic[1] == 'G' && magic[2] == 'U' &&
           magic[3] == 'F';
}

/**
 * Base-model compatibility of an adapter (embedded themis.base_model.*) with
 * the configured serving base model. A matching sha256 is authoritative;
 * otherwise GGUF file name and model name must agree where both are known.
 * @return Empty string if compatible, otherwise the reason.
 */
std::string checkBaseCompatibility(const std::map<std::string, std::string>& meta,
                                   const LoRAOrchestrator::TrainingDefaults& d) {
    const std::string name = metaValue(meta, "themis.base_model.name");
    const std::string gguf = metaValue(meta, "themis.base_model.gguf");
    const std::string sha = metaValue(meta, "themis.base_model.sha256");
    if (name.empty() && gguf.empty() && sha.empty()) {
        return "adapter metadata lacks base model identity (themis.base_model.name/gguf/sha256)";
    }
    if (!sha.empty() && !d.base_model_gguf_sha256.empty()) {
        return toLowerCopy(sha) == toLowerCopy(d.base_model_gguf_sha256)
                   ? std::string{}
                   : "base model sha256 mismatch (adapter " + sha + ", configured " +
                         d.base_model_gguf_sha256 + ")";
    }
    if (!gguf.empty() && !d.base_model_gguf.empty() &&
        fs::path(gguf).filename() != fs::path(d.base_model_gguf).filename()) {
        return "base model GGUF mismatch (adapter " + fs::path(gguf).filename().string() +
               ", configured " + fs::path(d.base_model_gguf).filename().string() + ")";
    }
    if (!name.empty() && !d.base_model.empty() && name != d.base_model) {
        return "base model mismatch (adapter " + name + ", configured " + d.base_model + ")";
    }
    return {};
}

/// A safetensors package that passed structural, identity and integrity checks.
struct VerifiedPackage {
    bool ok = false;
    std::string error;
    AdapterPackagePaths paths;
    SafetensorsInspection inspection;
    std::string tensors_sha256;
};

VerifiedPackage verifyPackage(const std::string& source,
                              const std::string& adapter_id,
                              const LoRAOrchestrator::TrainingDefaults& defaults) {
    VerifiedPackage v;
    v.paths = SafetensorsPackageValidator::resolvePackage(source);
    if (!v.paths.valid) {
        v.error = "invalid adapter package: " + v.paths.error;
        return v;
    }
    v.inspection = SafetensorsPackageValidator::inspectFile(v.paths.safetensors);
    if (!v.inspection.valid) {
        v.error = "invalid safetensors file: " + v.inspection.error;
        return v;
    }
    const auto& meta = v.inspection.metadata;
    const std::string embedded_id = metaValue(meta, "themis.adapter.id");
    if (embedded_id.empty()) {
        v.error = "safetensors __metadata__ lacks themis.adapter.id";
        return v;
    }
    if (embedded_id != adapter_id) {
        v.error = "themis.adapter.id '" + embedded_id + "' does not match adapter id '" + adapter_id + "'";
        return v;
    }
    const std::string method = metaValue(meta, "themis.adapter.method");
    if (method != "lora" && method != "adalora") {
        v.error = "themis.adapter.method must be 'lora' or 'adalora'";
        return v;
    }
    const std::string expected_sha = toLowerCopy(metaValue(meta, "themis.adapter.sha256_tensors"));
    if (expected_sha.empty()) {
        v.error = "safetensors __metadata__ lacks themis.adapter.sha256_tensors";
        return v;
    }
    v.tensors_sha256 = SafetensorsPackageValidator::sha256OfTensorData(v.paths.safetensors, v.inspection);
    if (v.tensors_sha256.empty()) {
        v.error = "cannot hash safetensors tensor data";
        return v;
    }
    if (v.tensors_sha256 != expected_sha) {
        v.error = "tensor data sha256 mismatch (embedded " + expected_sha + ", computed " +
                  v.tensors_sha256 + ")";
        return v;
    }
    const std::string compat = checkBaseCompatibility(meta, defaults);
    if (!compat.empty()) {
        v.error = compat;
        return v;
    }
    v.ok = true;
    return v;
}

/// Published artifact files of one adapter version.
struct StoredArtifact {
    bool ok = false;
    std::string error;
    fs::path version_dir;
    fs::path safetensors;
    fs::path gguf;
    std::uint64_t gguf_bytes = 0;
    json adapter_meta;  ///< themis.* metadata + "artifact" block.
};

/// Creates <root>/<adapter_id>/<version>/ and copies the verified package into it.
StoredArtifact storePackage(const std::string& artifact_root,
                            const std::string& adapter_id,
                            const std::string& version,
                            const VerifiedPackage& pkg) {
    StoredArtifact art;
    std::error_code ec;
    art.version_dir = fs::path(artifact_root) / adapter_id / version;
    if (fs::exists(art.version_dir, ec)) {
        art.error = "artifact version directory already exists: " + art.version_dir.string();
        return art;
    }
    fs::create_directories(art.version_dir, ec);
    if (ec) {
        art.error = "cannot create artifact directory: " + ec.message();
        return art;
    }
    art.safetensors = art.version_dir / kStoredSafetensors;
    fs::copy_file(pkg.paths.safetensors, art.safetensors, fs::copy_options::none, ec);
    if (!ec) {
        fs::copy_file(pkg.paths.adapter_config, art.version_dir / kStoredAdapterConfig,
                      fs::copy_options::none, ec);
    }
    if (ec) {
        art.error = "cannot store adapter package: " + ec.message();
        fs::remove_all(art.version_dir, ec);
        return art;
    }
    art.adapter_meta = json::object();
    for (const auto& [k, val] : pkg.inspection.metadata) {
        if (k.rfind("themis.", 0) == 0) {
            art.adapter_meta[k] = val;
        }
    }
    art.ok = true;
    return art;
}

/**
 * Verifies the GGUF at art.gguf, hashes it and writes the convenience manifest.
 * On failure the version directory is removed.
 */
bool finalizeArtifact(StoredArtifact& art, const VerifiedPackage& pkg, const json& extra,
                      const std::shared_ptr<AdapterProvenanceVerifier>& verifier,
                      bool require_signed) {
    std::error_code ec;
    const auto size = fs::file_size(art.gguf, ec);
    if (ec || size == 0 || !hasGgufMagic(art.gguf)) {
        art.error = "GGUF adapter missing or not a GGUF file: " + art.gguf.string();
        fs::remove_all(art.version_dir, ec);
        return false;
    }
    const auto gguf = lora_gguf::readAdapterGgufMetadata(art.gguf.string());
    if (!gguf.ok || gguf.tensor_count == 0 || gguf.adapter_type != "lora" ||
        gguf.architecture.empty()) {
        art.error = "GGUF output is not a structurally valid LoRA adapter: " +
                    (gguf.error.empty() ? art.gguf.string() : gguf.error);
        fs::remove_all(art.version_dir, ec);
        return false;
    }
    const auto requireStringMatch = [&](const char* key, const std::string& expected) {
        if (expected.empty()) {
            return true;
        }
        const auto it = gguf.kv.find(key);
        return it != gguf.kv.end() && it.value().is_string() &&
               it.value().get<std::string>() == expected;
    };
    if (!requireStringMatch("themis.adapter.id",
                            metaValue(pkg.inspection.metadata, "themis.adapter.id")) ||
        !requireStringMatch("themis.base_model.name",
                            metaValue(pkg.inspection.metadata, "themis.base_model.name")) ||
        !requireStringMatch("themis.base_model.gguf",
                            metaValue(pkg.inspection.metadata, "themis.base_model.gguf")) ||
        !requireStringMatch("themis.base_model.sha256",
                            metaValue(pkg.inspection.metadata, "themis.base_model.sha256"))) {
        art.error = "GGUF output identity does not match the validated safetensors package";
        fs::remove_all(art.version_dir, ec);
        return false;
    }
    bool has_gguf_provenance = false;
    for (auto it = gguf.kv.begin(); it != gguf.kv.end(); ++it) {
        has_gguf_provenance = has_gguf_provenance ||
                              it.key().rfind(provenance_keys::kPrefix, 0) == 0;
    }
    const bool package_is_signed =
        pkg.inspection.metadata.count(provenance_keys::kSignature) != 0;
    if (package_is_signed || has_gguf_provenance || require_signed) {
        if (!verifier) {
            art.error = "cannot verify GGUF provenance without a configured verifier";
            fs::remove_all(art.version_dir, ec);
            return false;
        }
        const auto provenance = verifier->verifyGgufKv(gguf.kv);
        if (!provenance.acceptable(require_signed || package_is_signed)) {
            art.error = "GGUF provenance rejected: " + provenance.error;
            fs::remove_all(art.version_dir, ec);
            return false;
        }
    }
    const std::string gguf_sha = SafetensorsPackageValidator::sha256OfFile(art.gguf);
    if (gguf_sha.empty()) {
        art.error = "cannot hash GGUF adapter";
        fs::remove_all(art.version_dir, ec);
        return false;
    }
    art.gguf_bytes = size;
    art.adapter_meta["artifact"] = {
        {"version_dir", art.version_dir.string()},
        {"safetensors_path", art.safetensors.string()},
        {"gguf_path", art.gguf.string()},
        {"gguf_sha256", gguf_sha},
        {"gguf_bytes", size},
        {"tensors_sha256", pkg.tensors_sha256},
        {"stored_at", isoUtcNow()}};
    for (auto it = extra.begin(); extra.is_object() && it != extra.end(); ++it) {
        art.adapter_meta[it.key()] = it.value();
    }
    json manifest = art.adapter_meta;
    manifest["note"] =
        "Convenience copy. Source of truth: themis.* keys embedded in the safetensors "
        "__metadata__ header and in the GGUF KV store.";
    std::ofstream out(art.version_dir / kStoredManifest, std::ios::trunc);
    out << manifest.dump(2);
    if (!out) {
        art.error = "cannot write adapter manifest";
        out.close();
        fs::remove_all(art.version_dir, ec);
        return false;
    }
    return true;
}

} // namespace

std::string LoRAOrchestrator::trainingReleaseMetricError(
    const TrainingJobRequest& request,
    const TrainingJobResult& result,
    std::optional<double> incumbent_eval_loss) {
    return validateTrainingReleaseMetrics(
        request, result, incumbent_eval_loss);
}

LoRAOrchestrator::LoRACanaryDecision
LoRAOrchestrator::evaluateLoRACanary(
    const LoRACanaryObservation& candidate,
    const LoRACanaryObservation& incumbent,
    const LoRACanaryPolicy& policy) {
    LoRACanaryDecision decision;
    const auto valid = [](const LoRACanaryObservation& value) {
        return value.p99_latency_ms > 0.0 &&
            std::isfinite(value.p99_latency_ms) &&
            value.golden_eval_nll > 0.0 &&
            std::isfinite(value.golden_eval_nll);
    };
    if (!valid(candidate) || !valid(incumbent)) {
        decision.reason = "canary observations are missing or non-finite";
        return decision;
    }
    if (candidate.request_count < policy.min_requests ||
        incumbent.request_count < policy.min_requests) {
        decision.reason = "canary did not collect the required request volume";
        return decision;
    }
    if (candidate.error_count > candidate.request_count ||
        incumbent.error_count > incumbent.request_count) {
        decision.reason = "canary error count exceeds request count";
        return decision;
    }
    decision.observed_error_rate =
        static_cast<double>(candidate.error_count) /
        static_cast<double>(candidate.request_count);
    decision.latency_regression =
        (candidate.p99_latency_ms - incumbent.p99_latency_ms) /
        incumbent.p99_latency_ms;
    decision.nll_regression =
        candidate.golden_eval_nll - incumbent.golden_eval_nll;
    if (decision.observed_error_rate > policy.max_error_rate) {
        decision.reason = "candidate canary error rate exceeded policy";
        return decision;
    }
    if (decision.latency_regression >
        policy.max_relative_p99_regression) {
        decision.reason = "candidate canary p99 latency regressed";
        return decision;
    }
    if (decision.nll_regression > policy.max_nll_regression) {
        decision.reason = "candidate canary golden NLL regressed";
        return decision;
    }
    decision.promote = true;
    decision.reason = "candidate passed bounded canary quality and runtime gates";
    return decision;
}

class LoRAOrchestrator::Impl {
public:
    /// Queued training work.
    struct WorkItem {
        std::string job_id;
        TrainingJobRequest request;
        std::shared_ptr<std::atomic<bool>> cancel;
        std::string version;
        TrainingDefaults defaults;  ///< Effective defaults (config.training or regeneration target).
        std::optional<TrainingSnapshotFingerprint> snapshot;  ///< Training-data snapshot (WP H).
        std::optional<std::string> snapshot_lease;            ///< Pin lease held for this job.
        std::shared_ptr<TrainingSnapshotReader> snapshot_reader;
        std::optional<TrainingSnapshotFingerprint> evaluation_snapshot;
        std::shared_ptr<TrainingSnapshotReader> evaluation_snapshot_reader;
    };

    explicit Impl(Config cfg) : config(std::move(cfg)) {}
    ~Impl() { shutdown(); }
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    Config config;
    std::atomic<bool> is_initialized{false};
    bool advanced_enabled = false;
    mutable std::shared_mutex state_mutex;
    std::condition_variable_any job_cv;  ///< Signalled on every job state change (with state_mutex).
    std::unordered_map<std::string, AdapterInfo> adapters;
    std::unordered_map<std::string, AdapterInfo> pending_previous_adapters;
    std::unordered_set<std::string> pending_new_adapters;
    std::unordered_map<std::string, std::vector<std::string>> versions;
    std::unordered_map<std::string, int> version_counter;
    std::unordered_map<std::string, JobInfo> jobs;
    std::unordered_set<std::string> waitable_training_jobs;
    std::unordered_map<std::string, std::shared_ptr<std::atomic<bool>>> cancel_flags;
    std::vector<EventCallback> callbacks;

    // Training / dynamic loading integration (guarded by state_mutex)
    std::shared_ptr<ILoRATrainingBackend> backend;
    AdapterRegistrar registrar;
    AdapterOwnerPublisher owner_publisher;
    AdapterOwnerActivator owner_activator;
    AdapterConverter converter;
    std::shared_ptr<MultiLoRAManager> lora_manager;
    std::shared_ptr<AdapterBlobStore> adapter_blob_store;

    // Training-data snapshot provenance & signing (guarded by state_mutex)
    std::shared_ptr<TrainingSnapshotReader> snapshot_reader;
    std::shared_ptr<AdapterProvenanceSigner> signer;
    std::shared_ptr<AdapterProvenanceVerifier> verifier;
    AdapterSignaturePolicy signature_policy;

    // Component instances for cross-shard sync
    std::shared_ptr<LoRAStorageService> storage_service;
    std::shared_ptr<AdapterConsistencyChecker> consistency_checker;

    // Provenance manager for cryptographic audit and MVCC snapshots
    LoRAProvenanceManager provenance_mgr;

    // Decision traceability (optional, non-blocking)
    std::shared_ptr<themis::llm::DecisionRecordYamlProcessor> dr_processor;

    // Worker pool (guarded by queue_mutex)
    std::mutex queue_mutex;
    std::condition_variable queue_cv;
    std::deque<WorkItem> queue;
    std::vector<std::thread> workers;
    bool stopping = false;

    /// Invoke event callbacks without holding any lock.
    void fire(EventType type, const std::string& adapter_id, const json& payload) noexcept {
        try {
            std::vector<EventCallback> cbs;
            {
                std::shared_lock<std::shared_mutex> lock(state_mutex);
                cbs = callbacks;
            }
            for (const auto& cb : cbs) {
                if (cb) {
                    try {
                        cb(type, adapter_id, payload);
                    } catch (const std::exception& e) {
                        spdlog::warn("LoRAOrchestrator: event callback threw: {}", e.what());
                    } catch (...) {
                        spdlog::warn("LoRAOrchestrator: event callback threw a non-standard exception");
                    }
                }
            }
        } catch (...) {
            spdlog::warn("LoRAOrchestrator: event dispatch allocation failed");
        }
    }

    /// Reserve the next version name for @p adapter_id. Caller holds state_mutex exclusively.
    std::string reserveVersion(const std::string& adapter_id) {
        int& counter = version_counter[adapter_id];
        const auto& existing = versions[adapter_id];
        counter = std::max<int>(counter, static_cast<int>(existing.size()));
        std::string candidate;
        std::error_code ec;
        do {
            ++counter;
            candidate = "v" + std::to_string(counter);
        } while (std::find(existing.begin(), existing.end(), candidate) != existing.end() ||
                 fs::exists(fs::path(config.training.artifact_root) / adapter_id / candidate, ec));
        return candidate;
    }

    /// Set a terminal state for @p job_id and wake waiters.
    void finishJob(const std::string& job_id, JobStatus status, const std::string& error,
                   const json& extra_metadata) {
        {
            std::unique_lock<std::shared_mutex> lock(state_mutex);
            auto it = jobs.find(job_id);
            if (it != jobs.end()) {
                it->second.status = status;
                it->second.error_message = error;
                it->second.updated_at = Clock::now();
                if (status == JobStatus::Completed) {
                    it->second.progress = 1.0f;
                }
                for (auto e = extra_metadata.begin(); extra_metadata.is_object() && e != extra_metadata.end(); ++e) {
                    it->second.metadata[e.key()] = e.value();
                }
            }
            cancel_flags.erase(job_id);
        }
        job_cv.notify_all();
    }

    void failTraining(const std::string& job_id, const std::string& adapter_id, const std::string& error,
                      const json& metadata = json::object()) {
        spdlog::warn("LoRAOrchestrator: training job {} for adapter '{}' failed: {}", job_id, adapter_id, error);
        finishJob(job_id, JobStatus::Failed, error, metadata);
        const json payload = {{"job_id", job_id}, {"error", error}};
        fire(EventType::TrainingFailed, adapter_id, payload);
        fire(EventType::JobFailed, adapter_id, payload);
    }

    /// Return a lease identifier when release could not be confirmed.
    json releaseLease(const std::optional<std::string>& lease,
                      const std::shared_ptr<TrainingSnapshotReader>& reader) {
        if (!lease) {
            return json::object();
        }
        if (!reader || !reader->releasePin(*lease)) {
            spdlog::warn("LoRAOrchestrator: failed to release snapshot pin {}", *lease);
            return {{"snapshot_unreleased_lease_id", *lease}};
        }
        return json::object();
    }

    /// Record a training job that is rejected before any training happens.
    std::string rejectJob(const std::string& adapter_id, const std::string& error, json metadata) {
        JobInfo job;
        job.job_id = makeJobId("train");
        job.type = JobType::Training;
        job.status = JobStatus::Failed;
        job.adapter_id = adapter_id;
        job.started_at = Clock::now();
        job.updated_at = job.started_at;
        job.error_message = error;
        job.metadata = metadata.is_object() ? std::move(metadata) : json::object();
        {
            std::unique_lock<std::shared_mutex> lock(state_mutex);
            jobs[job.job_id] = job;
        }
        job_cv.notify_all();
        spdlog::warn("LoRAOrchestrator: training job {} for adapter '{}' rejected: {}", job.job_id,
                     adapter_id, error);
        const json payload = {{"job_id", job.job_id}, {"error", error}};
        fire(EventType::TrainingFailed, adapter_id, payload);
        fire(EventType::JobFailed, adapter_id, payload);
        return job.job_id;
    }

    /**
     * Verify provenance of safetensors metadata under the current verifier.
     * Without a verifier, signed metadata is Invalid (cannot be checked) and
     * unsigned metadata is Unsigned.
     */
    ProvenanceVerification verifyMetadataProvenance(const std::map<std::string, std::string>& md) {
        std::shared_ptr<AdapterProvenanceVerifier> v;
        {
            std::shared_lock<std::shared_mutex> lock(state_mutex);
            v = verifier;
        }
        if (v) {
            return v->verifyMetadata(md);
        }
        ProvenanceVerification r;
        const bool has_provenance = std::any_of(md.begin(), md.end(), [](const auto& kv) {
            return kv.first.rfind(provenance_keys::kPrefix, 0) == 0;
        });
        r.status = has_provenance ? ProvenanceVerification::Status::Invalid
                                  : ProvenanceVerification::Status::Unsigned;
        r.error = has_provenance ? "adapter is signed but no provenance verifier is configured"
                                 : "adapter metadata carries no provenance signature";
        return r;
    }

    /**
     * Install the GGUF hot-load provenance check on @p mgr from the current
     * verifier/policy (caller holds state_mutex).  Captures by value so the
     * hook stays valid if the manager outlives the orchestrator.
     */
    void installHotLoadVerifier(const std::shared_ptr<MultiLoRAManager>& mgr) {
        if (!mgr) {
            return;
        }
        std::shared_ptr<AdapterProvenanceVerifier> v = verifier;
        const bool require = signature_policy.require_signed_hot_load;
        mgr->setAdapterMetadataVerifier([v, require](const std::string& lora_id, const json& kv,
                                                     std::string& error) {
            ProvenanceVerification r;
            if (v) {
                r = v->verifyGgufKv(kv);
            } else {
                bool has_provenance = false;
                for (auto it = kv.begin(); kv.is_object() && it != kv.end(); ++it) {
                    has_provenance = has_provenance || it.key().rfind(provenance_keys::kPrefix, 0) == 0;
                }
                r.status = has_provenance ? ProvenanceVerification::Status::Invalid
                                          : ProvenanceVerification::Status::Unsigned;
                r.error = has_provenance ? "adapter is signed but no provenance verifier is configured"
                                         : "adapter GGUF carries no provenance signature";
            }
            if (!r.acceptable(require)) {
                error = "adapter provenance rejected for '" + lora_id + "': " + r.error;
                return false;
            }
            return true;
        });
    }

    /// Call the registrar outside locks. @return registered flag.
    bool registerArtifact(const std::string& adapter_id, const StoredArtifact& art, std::string& error) {
        AdapterRegistrar reg;
        {
            std::shared_lock<std::shared_mutex> lock(state_mutex);
            reg = registrar;
        }
        if (!reg) {
            error = "no adapter registrar configured (adapter stored but not loaded)";
            return false;
        }
        try {
            return reg(adapter_id, art.gguf.string(), art.adapter_meta, error);
        } catch (const std::exception& e) {
            error = std::string("adapter registrar threw: ") + e.what();
            return false;
        } catch (...) {
            error = "adapter registrar threw a non-standard exception";
            return false;
        }
    }

    /// Record a published version in the adapter registry.
    void commitAdapter(const std::string& adapter_id, const std::string& version,
                       const StoredArtifact& art, const LoRAHyperparameters& hp,
                       std::size_t samples, bool registered, const std::string& description) {
        std::unique_lock<std::shared_mutex> lock(state_mutex);
        auto existing = adapters.find(adapter_id);
        AdapterInfo info = existing != adapters.end() ? existing->second : makeAdapterInfo(adapter_id, version);
        const auto now = Clock::now();
        info.version = version;
        info.hyperparameters = hp;
        info.is_loaded = registered;
        info.memory_bytes = static_cast<size_t>(art.gguf_bytes);
        info.base_model = art.adapter_meta.value("themis.base_model.name", config.training.base_model);
        if (!description.empty()) {
            info.description = description;
            info.metadata.description = description;
        }
        info.metadata.adapter_id = adapter_id;
        info.metadata.version = version;
        info.metadata.base_model = info.base_model;
        info.metadata.training_samples = static_cast<int>(samples);
        info.metadata.updated_at = now;
        if (const auto a = art.adapter_meta.find("artifact"); a != art.adapter_meta.end() && a->is_object()) {
            info.metadata.checksum = a->value("gguf_sha256", std::string{});
        }
        info.metadata.custom_metadata = art.adapter_meta;
        adapters[adapter_id] = std::move(info);
        versions[adapter_id].push_back(version);
    }

    void runJob(WorkItem& item);
    void enqueue(WorkItem item);
    void workerLoop();
    void shutdown();
    std::string submitTraining(const std::string& adapter_id, const TrainingData& data,
                               const LoRAHyperparameters& hp, bool async, json job_metadata,
                               const TrainingDefaults* defaults_override = nullptr,
                               std::optional<TrainingSnapshotFingerprint> snapshot = std::nullopt,
                               std::optional<std::string> snapshot_lease = std::nullopt,
                               std::shared_ptr<TrainingSnapshotReader> reader = nullptr);
    std::string finalizeProvenance(WorkItem& item, const VerifiedPackage& pkg, StoredArtifact& art,
                                   const TrainingJobResult& result);
};

void LoRAOrchestrator::Impl::enqueue(WorkItem item) {
    {
        std::lock_guard<std::mutex> lock(queue_mutex);
        if (!stopping) {
            if (workers.empty()) {
                const int n = std::max(1, config.max_concurrent_jobs);
                workers.reserve(static_cast<size_t>(n));
                for (int i = 0; i < n; ++i) {
                    workers.emplace_back([this] { workerLoop(); });
                }
            }
            queue.push_back(std::move(item));
            queue_cv.notify_one();
            return;
        }
    }
    const auto release_metadata = releaseLease(item.snapshot_lease, item.snapshot_reader);
    finishJob(item.job_id, JobStatus::Cancelled, "orchestrator shutting down", release_metadata);
}

void LoRAOrchestrator::Impl::workerLoop() {
    for (;;) {
        WorkItem item;
        {
            std::unique_lock<std::mutex> lock(queue_mutex);
            queue_cv.wait(lock, [this] { return stopping || !queue.empty(); });
            if (stopping) {
                return;
            }
            item = std::move(queue.front());
            queue.pop_front();
        }
        try {
            runJob(item);
        } catch (const std::exception& error) {
            finishJob(
                item.job_id, JobStatus::Failed,
                std::string("training worker exception: ") + error.what(),
                {});
        } catch (...) {
            finishJob(
                item.job_id, JobStatus::Failed,
                "training worker threw a non-standard exception",
                {});
        }
    }
}

void LoRAOrchestrator::Impl::shutdown() {
    std::deque<WorkItem> pending;
    std::vector<std::thread> to_join;
    {
        std::lock_guard<std::mutex> lock(queue_mutex);
        stopping = true;
        pending.swap(queue);
        to_join.swap(workers);
    }
    {
        std::unique_lock<std::shared_mutex> lock(state_mutex);
        for (auto& [id, flag] : cancel_flags) {
            flag->store(true);
        }
    }
    for (const auto& w : pending) {
        const auto release_metadata = releaseLease(w.snapshot_lease, w.snapshot_reader);
        {
            std::unique_lock<std::shared_mutex> lock(state_mutex);
            auto it = jobs.find(w.job_id);
            if (it != jobs.end() && !isTerminal(it->second.status)) {
                it->second.status = JobStatus::Cancelled;
                it->second.error_message = "orchestrator shutting down";
                it->second.updated_at = Clock::now();
                it->second.metadata.update(release_metadata);
            }
            cancel_flags.erase(w.job_id);
        }
    }
    queue_cv.notify_all();
    job_cv.notify_all();
    for (auto& t : to_join) {
        if (t.joinable()) {
            t.join();
        }
    }
}

void LoRAOrchestrator::Impl::runJob(WorkItem& item) {
    const std::string& job_id = item.job_id;
    const std::string& adapter_id = item.request.adapter_id;
    const std::atomic<bool>& cancel = *item.cancel;

    // A snapshot pin is kept only for a published adapter; every other exit
    // (failure, cancellation) releases it.
    struct LeaseGuard {
        Impl* impl;
        const std::optional<std::string>& lease;
        const std::shared_ptr<TrainingSnapshotReader>& reader;
        bool keep = false;
        json release() {
            keep = true;
            return impl->releaseLease(lease, reader);
        }
        ~LeaseGuard() {
            if (!keep) {
                (void)impl->releaseLease(lease, reader);
            }
        }
    } lease_guard{this, item.snapshot_lease, item.snapshot_reader};

    auto fail_job = [&](const std::string& error) {
        const auto release_metadata = lease_guard.release();
        failTraining(job_id, adapter_id, error, release_metadata);
    };
    auto cancel_job = [&] {
        const auto release_metadata = lease_guard.release();
        finishJob(job_id, JobStatus::Cancelled, "cancelled", release_metadata);
    };

    std::shared_ptr<ILoRATrainingBackend> be;
    bool already_cancelled = false;
    {
        std::unique_lock<std::shared_mutex> lock(state_mutex);
        auto it = jobs.find(job_id);
        if (it == jobs.end() || isTerminal(it->second.status)) {
            cancel_flags.erase(job_id);
            return;
        }
        if (cancel.load()) {
            already_cancelled = true;
        } else {
            it->second.status = JobStatus::Running;
            it->second.updated_at = Clock::now();
            be = backend;
        }
    }
    if (already_cancelled) {
        cancel_job();
        return;
    }
    job_cv.notify_all();
    if (!be) {
        fail_job("no training backend configured");
        return;
    }
    const json started = {{"job_id", job_id}, {"version", item.version}, {"backend", be->name()}};
    fire(EventType::JobStarted, adapter_id, started);
    fire(EventType::TrainingStarted, adapter_id, started);

    auto on_progress = [this, &job_id](const TrainingProgress& p) {
        {
            std::unique_lock<std::shared_mutex> lock(state_mutex);
            auto it = jobs.find(job_id);
            if (it != jobs.end() && it->second.status == JobStatus::Running) {
                it->second.progress = std::clamp(p.progress, 0.0f, 1.0f);
                it->second.updated_at = Clock::now();
                json prog = {{"phase", p.phase},
                             {"step", p.step},
                             {"total_steps", p.total_steps},
                             {"train_loss", p.train_loss}};
                if (p.eval_loss >= 0.0) {
                    prog["eval_loss"] = p.eval_loss;
                }
                it->second.metadata["progress"] = std::move(prog);
            }
        }
        job_cv.notify_all();
    };

    TrainingJobResult result;
    try {
        result = be->train(item.request, on_progress, cancel);
    } catch (const std::exception& e) {
        result = TrainingJobResult{};
        result.error = std::string("training backend threw: ") + e.what();
    } catch (...) {
        result = TrainingJobResult{};
        result.error = "training backend threw a non-standard exception";
    }

    bool cancellation_requested;
    {
        std::unique_lock<std::shared_mutex> lock(state_mutex);
        cancellation_requested = cancel.load() || (!result.success && result.error == "cancelled");
        // Publication is not interruptible; reject new cancellation requests
        // once the worker has crossed this boundary.
        cancel_flags.erase(job_id);
    }
    if (cancellation_requested) {
        cancel_job();
        return;
    }
    if (!result.success) {
        fail_job(result.error.empty() ? "training failed (no error reported)" : result.error);
        return;
    }
    if (item.evaluation_snapshot) {
        if (!item.evaluation_snapshot_reader) {
            fail_job("golden evaluation snapshot reader is no longer available");
            return;
        }
        const auto verification =
            item.evaluation_snapshot_reader->verify(
                *item.evaluation_snapshot, true,
                "lora-golden-release:" + adapter_id);
        const auto release_metadata = releaseLease(
            verification.lease_id, item.evaluation_snapshot_reader);
        if (!verification.ok || !verification.lease_durable ||
            !release_metadata.empty()) {
            fail_job("ThemisDB golden evaluation snapshot changed or could "
                     "not be verified at release: " + verification.error);
            return;
        }
    }
    std::optional<double> incumbent_eval_loss;
    bool incumbent_missing_metrics = false;
    {
        std::shared_lock<std::shared_mutex> lock(state_mutex);
        const auto incumbent = adapters.find(adapter_id);
        if (incumbent != adapters.end()) {
            const auto metrics = incumbent->second.metadata.custom_metadata.find("metrics");
            if (metrics == incumbent->second.metadata.custom_metadata.end() ||
                !metrics->is_object() || !metrics->contains("eval_loss") ||
                !(*metrics)["eval_loss"].is_number()) {
                incumbent_missing_metrics =
                    item.request.require_incumbent_improvement;
            } else {
                incumbent_eval_loss =
                    (*metrics)["eval_loss"].get<double>();
            }
        }
    }
    if (incumbent_missing_metrics) {
        fail_job("incumbent adapter has no finite eval_loss release metric");
        return;
    }
    if (const auto metric_error =
            LoRAOrchestrator::trainingReleaseMetricError(
                item.request, result, incumbent_eval_loss);
        !metric_error.empty()) {
        fail_job(metric_error);
        return;
    }

    // ── Publish: a job is Completed only with a validated, stored artifact ──
    if (result.gguf_adapter_path.empty()) {
        fail_job("backend reported success without a GGUF adapter");
        return;
    }
    std::string safetensors_src;
    if (result.raw_report.is_object()) {
        safetensors_src = result.raw_report.value("safetensors_path", std::string{});
    }
    if (safetensors_src.empty()) {
        fail_job("backend reported success without a safetensors distribution package "
                 "(raw_report.safetensors_path)");
        return;
    }
    const VerifiedPackage pkg = verifyPackage(safetensors_src, adapter_id, item.defaults);
    if (!pkg.ok) {
        fail_job("trained package rejected: " + pkg.error);
        return;
    }
    StoredArtifact art = storePackage(item.defaults.artifact_root, adapter_id, item.version, pkg);
    if (!art.ok) {
        fail_job(art.error);
        return;
    }
    art.gguf = art.version_dir / kStoredGguf;
    {
        const std::string prov_error = finalizeProvenance(item, pkg, art, result);
        if (!prov_error.empty()) {
            std::error_code ec;
            fs::remove_all(art.version_dir, ec);
            fail_job(prov_error);
            return;
        }
    }
    json metrics = {{"train_loss", result.train_loss},
                          {"eval_loss", result.eval_loss},
                          {"eval_perplexity", result.eval_perplexity},
                          {"baseline_eval_loss", result.baseline_eval_loss},
                          {"train_samples", result.train_samples},
                          {"eval_samples", result.eval_samples},
                          {"evaluation_dataset_id", result.evaluation_dataset_id},
                          {"evaluation_dataset_version",
                           result.evaluation_dataset_version},
                          {"rank_pattern", result.rank_pattern}};
    metrics["slice_metrics"] = result.slice_metrics;
    metrics["baseline_eval_loss_delta"] =
        result.baseline_eval_loss - result.eval_loss;
    metrics["baseline_eval_loss_relative_drift"] =
        (result.eval_loss - result.baseline_eval_loss) /
        std::max(std::abs(result.baseline_eval_loss), 1.0e-12);
    if (incumbent_eval_loss) {
        metrics["incumbent_eval_loss"] = *incumbent_eval_loss;
        metrics["incumbent_eval_loss_delta"] =
            *incumbent_eval_loss - result.eval_loss;
        metrics["incumbent_relative_drift"] =
            (result.eval_loss - *incumbent_eval_loss) /
            std::max(std::abs(*incumbent_eval_loss), 1.0e-12);
    }
    if (item.evaluation_snapshot) {
        metrics["evaluation_snapshot_verified"] = true;
        metrics["evaluation_snapshot_hlc_ts"] =
            item.evaluation_snapshot->hlc_ts;
        metrics["evaluation_snapshot_merkle_root"] =
            item.evaluation_snapshot->merkle_root;
    } else {
        metrics["evaluation_snapshot_verified"] = false;
    }
    json artifact_extra = {{"metrics", metrics}, {"backend", be->name()}};
    if (item.snapshot_lease) {
        artifact_extra["snapshot_lease_id"] = *item.snapshot_lease;
    }
    std::shared_ptr<AdapterProvenanceVerifier> verifier_snapshot;
    bool require_signed_training = true;
    {
        std::shared_lock<std::shared_mutex> lock(state_mutex);
        verifier_snapshot = verifier;
        require_signed_training = signature_policy.require_signed_training;
    }
    if (!finalizeArtifact(art, pkg, artifact_extra, verifier_snapshot, require_signed_training)) {
        fail_job(art.error);
        return;
    }
    try {
        const std::string gguf_sha =
            art.adapter_meta.value("artifact", json::object()).value("gguf_sha256", std::string{});
        const std::string safetensors_sha =
            SafetensorsPackageValidator::sha256OfFile(art.safetensors);
        if (gguf_sha.empty() || safetensors_sha.empty()) {
            throw std::runtime_error("cannot derive whole-file CAS digests");
        }
        std::shared_ptr<AdapterBlobStore> cas_store;
        {
            std::unique_lock<std::shared_mutex> lock(state_mutex);
            if (std::filesystem::weakly_canonical(
                    item.defaults.cas_root) !=
                std::filesystem::weakly_canonical(
                    config.training.cas_root)) {
                throw std::runtime_error(
                    "training job CAS root differs from the orchestrator store");
            }
            if (!adapter_blob_store) {
                adapter_blob_store =
                    std::make_shared<AdapterBlobStore>(
                        config.training.cas_root);
            }
            cas_store = adapter_blob_store;
        }
        const json cas_artifacts = prepareAdapterArtifacts(
            *cas_store,
            AdapterArtifactInput{art.gguf, gguf_sha},
            AdapterArtifactInput{art.safetensors, safetensors_sha});
        art.adapter_meta["artifact"]["cas_artifacts"] = cas_artifacts;
        art.adapter_meta["artifact"]["cas_root"] =
            fs::weakly_canonical(item.defaults.cas_root).lexically_normal().string();

        json manifest = art.adapter_meta;
        manifest["note"] =
            "Convenience copy. Source of truth: themis.* keys embedded in the safetensors "
            "__metadata__ header and in the GGUF KV store.";
        std::ofstream out(art.version_dir / kStoredManifest, std::ios::trunc);
        out << manifest.dump(2);
        if (!out) {
            throw std::runtime_error("cannot update adapter manifest with CAS descriptors");
        }
    } catch (const std::exception& error) {
        std::error_code ec;
        fs::remove_all(art.version_dir, ec);
        fail_job(std::string("adapter CAS preparation failed: ") + error.what());
        return;
    }

    AdapterOwnerPublisher owner_publisher_snapshot;
    AdapterOwnerActivator owner_activator_snapshot;
    {
        std::shared_lock<std::shared_mutex> lock(state_mutex);
        owner_publisher_snapshot = owner_publisher;
        owner_activator_snapshot = owner_activator;
    }
    std::string publication_request_id;
    if (owner_publisher_snapshot) {
        if (!owner_activator_snapshot) {
            fail_job("adapter owner activation callback is not configured");
            return;
        }
    }
    std::string reg_error;
    if (owner_publisher_snapshot) {
        art.adapter_meta["themis.raft.activation_pending"] = true;
    }
    const bool registered = registerArtifact(adapter_id, art, reg_error);
    if (owner_publisher_snapshot && !registered) {
        fail_job("adapter owner publication runtime registration failed: " +
                 reg_error);
        return;
    }
    if (owner_publisher_snapshot) {
        {
            std::shared_lock<std::shared_mutex> lock(state_mutex);
            if (!lora_manager ||
                !lora_manager->isLoRAStaged(adapter_id)) {
                fail_job(
                    "adapter owner activation requires a staged runtime adapter");
                return;
            }
        }
        try {
            std::string publish_error;
            if (owner_publisher_snapshot(
                    adapter_id, item.version, art.adapter_meta,
                    publication_request_id, publish_error)) {
                // Continue with activation below.
            } else {
                throw std::runtime_error(
                    publish_error.empty()
                        ? "adapter owner Raft publication failed"
                        : publish_error);
            }
        } catch (...) {
            std::shared_ptr<MultiLoRAManager> manager;
            {
                std::shared_lock<std::shared_mutex> lock(state_mutex);
                manager = lora_manager;
            }
            if (manager) {
                (void)manager->discardStagedLoRA(adapter_id);
            }
            std::error_code ec;
            fs::remove_all(art.version_dir, ec);
            try {
                throw;
            } catch (const std::exception& error) {
                fail_job(error.what());
            } catch (...) {
                fail_job(
                    "adapter owner Raft publication threw a "
                    "non-standard exception");
            }
            return;
        }
        try {
            std::string activation_error;
            if (!owner_activator_snapshot(
                    adapter_id, item.version, art.adapter_meta,
                    publication_request_id, activation_error)) {
                throw std::runtime_error(
                    activation_error.empty()
                        ? "adapter owner activation failed"
                        : activation_error);
            }
        } catch (...) {
            std::shared_ptr<MultiLoRAManager> manager;
            {
                std::shared_lock<std::shared_mutex> lock(state_mutex);
                manager = lora_manager;
            }
            if (manager) {
                (void)manager->discardStagedLoRA(adapter_id);
            }
            try {
                throw;
            } catch (const std::exception& error) {
                fail_job(error.what());
            } catch (...) {
                fail_job(
                    "adapter owner activation threw a "
                    "non-standard exception");
            }
            return;
        }
        std::shared_ptr<MultiLoRAManager> manager;
        {
            std::shared_lock<std::shared_mutex> lock(state_mutex);
            manager = lora_manager;
        }
        if (!manager || !manager->admitLoRA(adapter_id)) {
            if (manager) {
                (void)manager->discardStagedLoRA(adapter_id);
            }
            fail_job("adapter reached Raft ACTIVE but runtime admission failed");
            return;
        }
        art.adapter_meta["themis.raft.activation_pending"] = false;
    }
    lease_guard.keep = true;
    if (!registered) {
        spdlog::warn("LoRAOrchestrator: adapter '{}' {} published but not registered: {}",
                     adapter_id, item.version, reg_error);
    }
    commitAdapter(adapter_id, item.version, art, item.request.hyperparameters,
                  item.request.data.samples.size(), registered, {});

    json done = {{"version", item.version},
                 {"metrics", metrics},
                 {"artifact", art.adapter_meta["artifact"]},
                 {"registered", registered}};
    if (!registered) {
        done["registration_error"] = reg_error;
    }
    finishJob(job_id, JobStatus::Completed, {}, done);
    done["job_id"] = job_id;
    fire(EventType::TrainingCompleted, adapter_id, done);
    fire(EventType::JobCompleted, adapter_id, done);
    if (registered) {
        fire(EventType::AdapterLoaded, adapter_id, done);
    }
}

/**
 * Embed the training-snapshot fingerprint and the provenance signature into the
 * stored safetensors package and produce the GGUF at art.gguf.
 *
 * Without snapshot and signer the backend's GGUF is copied unchanged.
 * Otherwise: re-read the snapshot (fail if the Merkle root changed since
 * capture) → merge themis.training.snapshot.* → sign (canonical JSON incl.
 * themis.adapter.sha256_tensors) → rewrite the stored safetensors header →
 * self-verify → regenerate the GGUF from the signed package via the converter
 * (which passes all themis.* header keys through to the GGUF KV store).
 * @return Empty string on success, otherwise the error.
 */
std::string LoRAOrchestrator::Impl::finalizeProvenance(WorkItem& item, const VerifiedPackage& pkg,
                                                      StoredArtifact& art,
                                                      const TrainingJobResult& result) {
    std::shared_ptr<TrainingSnapshotReader> reader;
    std::shared_ptr<AdapterProvenanceSigner> sig;
    std::shared_ptr<AdapterProvenanceVerifier> ver;
    AdapterSignaturePolicy policy;
    AdapterConverter conv;
    {
        std::shared_lock<std::shared_mutex> lock(state_mutex);
        reader = item.snapshot_reader;
        sig = signer;
        ver = verifier;
        policy = signature_policy;
        conv = converter;
    }
    if (!sig && policy.require_signed_training) {
        return "adapter signing is required by policy but no signer is configured";
    }
    std::error_code ec;
    if (!item.snapshot && !sig) {
        fs::copy_file(result.gguf_adapter_path, art.gguf, fs::copy_options::none, ec);
        return ec ? "cannot store GGUF adapter: " + result.gguf_adapter_path : std::string{};
    }

    std::map<std::string, std::string> md = pkg.inspection.metadata;
    if (item.snapshot) {
        if (!reader) {
            return "training snapshot reader no longer configured; cannot re-verify snapshot";
        }
        // Detects changes visible now, not delayed commits after this check.
        const TrainingSnapshotRead check = reader->verify(*item.snapshot, /*acquire_pin=*/false, {});
        if (!check.ok) {
            return "training snapshot changed during the job; adapter not published: " + check.error;
        }
        for (const auto& [k, v] : item.snapshot->toMetadata()) {
            md[k] = v;
        }
    }
    std::string err;
    if (sig) {
        if (!sig->sign(md, &err)) {
            return "adapter provenance signing failed: " + err;
        }
    }
    if (!rewriteSafetensorsMetadata(art.safetensors, md, &err)) {
        return "cannot embed provenance into safetensors package: " + err;
    }
    if (sig) {
        if (!ver) {
            if (policy.require_signed_training) {
                return "no provenance verifier configured to self-check the signed adapter";
            }
        } else {
            const ProvenanceVerification self = ver->verifySafetensorsFile(art.safetensors);
            if (self.status != ProvenanceVerification::Status::Verified) {
                return "signed adapter failed provenance self-verification: " + self.error;
            }
        }
    }
    if (!conv) {
        return "no safetensors->GGUF converter configured; cannot embed provenance into GGUF";
    }
    json themis_md = json::object();
    for (const auto& [k, v] : md) {
        if (k.rfind("themis.", 0) == 0) {
            themis_md[k] = v;
        }
    }
    TrainingJobResult conv_result;
    try {
        conv_result = conv(art.version_dir.string(), themis_md, art.gguf.string());
    } catch (const std::exception& e) {
        conv_result = TrainingJobResult{};
        conv_result.error = std::string("converter threw: ") + e.what();
    } catch (...) {
        conv_result = TrainingJobResult{};
        conv_result.error =
            "converter threw a non-standard exception";
    }
    if (conv_result.success && !conv_result.gguf_adapter_path.empty() &&
        fs::path(conv_result.gguf_adapter_path) != art.gguf) {
        fs::copy_file(conv_result.gguf_adapter_path, art.gguf, fs::copy_options::overwrite_existing, ec);
    }
    if (!conv_result.success || ec) {
        return "GGUF regeneration from signed package failed: " +
               (conv_result.error.empty() ? (ec ? ec.message() : std::string("unknown error"))
                                          : conv_result.error);
    }
    for (auto it = themis_md.begin(); it != themis_md.end(); ++it) {
        art.adapter_meta[it.key()] = it.value();
    }
    if (item.snapshot) {
        art.adapter_meta["training_snapshot"] = {{"verified_at", isoUtcNow()},
                                                 {"pinned", item.snapshot->pinned}};
    }
    return {};
}

std::string LoRAOrchestrator::Impl::submitTraining(const std::string& adapter_id,
                                                  const TrainingData& data,
                                                  const LoRAHyperparameters& hp,
                                                  bool async,
                                                  json job_metadata,
                                                  const TrainingDefaults* defaults_override,
                                                  std::optional<TrainingSnapshotFingerprint> snapshot,
                                                  std::optional<std::string> snapshot_lease,
                                                  std::shared_ptr<TrainingSnapshotReader> reader) {
    JobInfo job;
    job.job_id = makeJobId("train");
    job.type = JobType::Training;
    job.status = JobStatus::Pending;
    job.adapter_id = adapter_id;
    job.started_at = Clock::now();
    job.updated_at = job.started_at;
    job.metadata = job_metadata.is_object() ? std::move(job_metadata) : json::object();
    job.metadata["dataset_id"] = data.dataset_name;
    job.metadata["samples"] = data.samples.size();

    std::string error;
    if (!isValidAdapterId(adapter_id)) {
        error = "invalid adapter_id: must match [A-Za-z0-9_.-]{1,128} and not be '.' or '..'";
    } else if (data.samples.size() < 2) {
        error = "at least 2 training samples are required (train/holdout split)";
    }

    WorkItem item;
    {
        std::unique_lock<std::shared_mutex> lock(state_mutex);
        if (error.empty() && !backend) {
            error = "no training backend configured";
        }
        if (error.empty() && signature_policy.require_signed_training && !signer) {
            error = "adapter signing is required by policy but no signer is configured";
        }
        if (error.empty() && (snapshot || signer) && !converter) {
            error = "a safetensors->GGUF converter is required to embed snapshot/provenance metadata";
        }
        if (error.empty()) {
            item.version = reserveVersion(adapter_id);
            item.cancel = std::make_shared<std::atomic<bool>>(false);
            cancel_flags[job.job_id] = item.cancel;
            job.metadata["version"] = item.version;
            job.metadata["method"] = config.training.method == AdapterTrainingMethod::AdaLoRA ? "adalora" : "lora";
        } else {
            job.status = JobStatus::Failed;
            job.error_message = error;
        }
        if (error.empty()) {
            jobs[job.job_id] = job;
            waitable_training_jobs.insert(job.job_id);
        }
    }

    if (!error.empty()) {
        job.metadata.update(releaseLease(snapshot_lease, reader));
        {
            std::unique_lock<std::shared_mutex> lock(state_mutex);
            jobs[job.job_id] = job;
        }
        job_cv.notify_all();
        spdlog::warn("LoRAOrchestrator: training job {} for adapter '{}' rejected: {}", job.job_id,
                     adapter_id, error);
        const json payload = {{"job_id", job.job_id}, {"error", error}};
        fire(EventType::TrainingFailed, adapter_id, payload);
        fire(EventType::JobFailed, adapter_id, payload);
        return job.job_id;
    }

    item.defaults = defaults_override ? *defaults_override : config.training;
    item.snapshot = std::move(snapshot);
    item.snapshot_lease = std::move(snapshot_lease);
    item.snapshot_reader = std::move(reader);
    job_cv.notify_all();
    const auto& d = item.defaults;
    std::string impl_error;
    const bool require_golden_evaluation =
        d.require_golden_evaluation || d.golden_evaluation_snapshot.has_value();
    if (require_golden_evaluation) {
        if (!d.golden_evaluation_snapshot) {
            impl_error = "release policy requires a ThemisDB golden evaluation snapshot";
        } else {
            std::shared_ptr<TrainingSnapshotReader> evaluation_reader;
            {
                std::shared_lock<std::shared_mutex> lock(state_mutex);
                evaluation_reader = item.snapshot_reader
                    ? item.snapshot_reader
                    : this->snapshot_reader;
            }
            if (!evaluation_reader) {
                impl_error = "no ThemisDB snapshot reader for golden evaluation";
            } else {
                const auto evaluation =
                    evaluation_reader->verify(
                        *d.golden_evaluation_snapshot, true,
                        "lora-golden:" + adapter_id);
                auto evaluation_data = snapshotRowsToData(evaluation);
                const bool preserved =
                    evaluation_data.success &&
                    evaluation.ok &&
                    evaluation_data.skipped_rows == 0 &&
                    static_cast<uint64_t>(evaluation_data.data.samples.size()) ==
                        evaluation.fingerprint.record_count;
                const auto release_metadata =
                    releaseLease(evaluation.lease_id, evaluation_reader);
                if (!evaluation.ok || !preserved) {
                    impl_error = "ThemisDB golden evaluation snapshot unusable: " +
                        (evaluation.ok ? evaluation_data.error : evaluation.error);
                } else if (!evaluation.lease_durable) {
                    impl_error = "ThemisDB golden evaluation snapshot requires a durable pin";
                } else if (!release_metadata.empty()) {
                    impl_error = "could not release ThemisDB golden evaluation pin";
                } else {
                    item.evaluation_snapshot =
                        d.golden_evaluation_snapshot;
                    item.evaluation_snapshot_reader = evaluation_reader;
                    item.request.evaluation_data =
                        std::move(evaluation_data.data);
                    item.request.evaluation_dataset_id =
                        evaluation.fingerprint.collection;
                    item.request.evaluation_dataset_version =
                        std::to_string(evaluation.fingerprint.hlc_ts) +
                        ":" + evaluation.fingerprint.merkle_root;
                }
            }
        }
        if (!impl_error.empty()) {
            const auto release_metadata =
                releaseLease(item.snapshot_lease, item.snapshot_reader);
            failTraining(job.job_id, adapter_id, impl_error, release_metadata);
            return job.job_id;
        }
    }
    item.job_id = job.job_id;
    TrainingJobRequest& req = item.request;
    req.job_id = job.job_id;
    req.adapter_id = adapter_id;
    req.data = data;
    if (!req.data.metadata.is_object()) {
        req.data.metadata = json::object();
    }
    // Passed to the backend for embedding into safetensors __metadata__ / GGUF KV.
    req.data.metadata["themis.adapter.version"] = item.version;
    req.data.metadata["themis.training.dataset_id"] = data.dataset_name;
    req.data.metadata["themis.base_model.sha256"] = d.base_model_gguf_sha256;
    req.hyperparameters = hp;
    req.method = d.method;
    req.adalora = d.adalora;
    req.base_model = d.base_model;
    req.base_model_gguf = d.base_model_gguf;
    req.output_dir = (fs::path(d.work_root) / adapter_id / job.job_id).string();
    req.holdout_fraction = d.holdout_fraction;
    req.seed = d.seed;
    req.require_improvement = d.require_improvement;
    req.min_eval_loss_improvement = d.min_eval_loss_improvement;
    req.require_incumbent_improvement = d.require_incumbent_improvement;
    req.max_slice_regression = d.max_slice_regression;
    req.require_golden_evaluation = require_golden_evaluation;

    fire(EventType::JobQueued, adapter_id, json{{"job_id", job.job_id}, {"version", item.version}});
    if (async) {
        enqueue(std::move(item));
    } else {
        runJob(item);
    }
    return job.job_id;
}

LoRAOrchestrator::LoRAOrchestrator(const Config& config) : impl_(std::make_unique<Impl>(config)) {
    // Initialize storage service using provided config
    impl_->storage_service = std::make_shared<LoRAStorageService>(config.storage_config);

    // Initialize consistency checker
    AdapterConsistencyChecker::Config checker_config;
    checker_config.enable_checksums = true;
    checker_config.enable_signatures = true;
    impl_->consistency_checker = std::make_shared<AdapterConsistencyChecker>(checker_config);

    impl_->is_initialized = true;
    spdlog::info("LoRA Orchestrator initialized with storage and consistency checker");
}

LoRAOrchestrator::LoRAOrchestrator() : LoRAOrchestrator(Config{}) {}

LoRAOrchestrator::~LoRAOrchestrator() = default;

const LoRAOrchestrator::Config& LoRAOrchestrator::getConfig() const noexcept {
    return impl_->config;
}

void LoRAOrchestrator::setTrainingBackend(std::shared_ptr<ILoRATrainingBackend> backend) {
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    impl_->backend = std::move(backend);
}

void LoRAOrchestrator::setAdapterBlobStore(
    std::shared_ptr<AdapterBlobStore> store) {
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    impl_->adapter_blob_store = std::move(store);
}

void LoRAOrchestrator::setAdapterRegistrar(AdapterRegistrar registrar) {
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    impl_->registrar = std::move(registrar);
}

void LoRAOrchestrator::setAdapterOwnerPublisher(
    AdapterOwnerPublisher publisher) {
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    impl_->owner_publisher = std::move(publisher);
}

void LoRAOrchestrator::setAdapterOwnerActivator(
    AdapterOwnerActivator activator) {
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    impl_->owner_activator = std::move(activator);
}

bool LoRAOrchestrator::registerReplicatedAdapter(
    const std::string& adapter_id,
    uint64_t version,
    const json& manifest,
    const std::string& gguf_path,
    std::string& error) {
    error.clear();
    if (!isValidAdapterId(adapter_id) ||
        version == 0 ||
        !manifest.is_object() ||
        manifest.value("adapter_id", "") != adapter_id) {
        throw std::invalid_argument(
            "replicated adapter identity or manifest is invalid");
    }
    if (!manifest.contains("base_model") ||
        !manifest["base_model"].is_object() ||
        !manifest.contains("artifacts") ||
        !manifest["artifacts"].is_array()) {
        throw std::invalid_argument(
            "replicated adapter manifest lacks base-model or artifact metadata");
    }

    const auto& base_model = manifest["base_model"];
    const auto base_name = base_model.value("name", std::string{});
    const auto base_gguf_sha =
        base_model.value("gguf_sha256", std::string{});
    if (base_name.empty() || base_gguf_sha.size() != 64) {
        throw std::invalid_argument(
            "replicated adapter base-model identity is invalid");
    }
    if (!impl_->config.training.base_model_gguf_sha256.empty() &&
        impl_->config.training.base_model_gguf_sha256 != base_gguf_sha) {
        error = "replicated adapter base-model SHA-256 mismatch";
        return false;
    }

    const json* serving_artifact = nullptr;
    for (const auto& artifact : manifest["artifacts"]) {
        if (artifact.is_object() &&
            artifact.value("role", "") == "serving" &&
            artifact.value("format", "") == "gguf") {
            serving_artifact = &artifact;
            break;
        }
    }
    if (!serving_artifact) {
        throw std::invalid_argument(
            "replicated adapter manifest lacks a serving GGUF artifact");
    }
    const auto serving_sha =
        serving_artifact->value("sha256", std::string{});
    if (serving_sha.size() != 64) {
        throw std::invalid_argument(
            "replicated serving GGUF digest is invalid");
    }

    std::error_code filesystem_error;
    if (gguf_path.empty() ||
        !std::filesystem::is_regular_file(gguf_path, filesystem_error) ||
        filesystem_error) {
        error = "replicated serving GGUF is missing";
        return false;
    }
    if (SafetensorsPackageValidator::sha256OfFile(gguf_path) != serving_sha) {
        error = "replicated serving GGUF SHA-256 mismatch";
        return false;
    }

    AdapterRegistrar registrar;
    {
        std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
        registrar = impl_->registrar;
    }
    if (!registrar) {
        error = "no adapter registrar configured";
        return false;
    }

    const auto version_name = "v" + std::to_string(version);
    json custom_metadata = {
        {"themis.adapter.id", adapter_id},
        {"themis.adapter.version", version_name},
        {"themis.adapter.method",
         manifest.value("method", std::string{"adalora"})},
        {"themis.base_model.name", base_name},
        {"themis.base_model.sha256", base_gguf_sha},
        {"themis.raft.activation_pending", true},
        {"themis.base_model.gguf",
         impl_->config.training.base_model_gguf},
        {"artifact", {
            {"version_dir",
             std::filesystem::path(gguf_path).parent_path().string()},
            {"gguf_path", gguf_path},
            {"gguf_sha256", serving_sha},
            {"gguf_bytes",
             serving_artifact->value("size", uint64_t{0})},
        }},
        {"themis.replicated", {
            {"tenant_id", manifest.value("tenant_id", std::string{})},
            {"domain", manifest.value("domain", json::object())},
            {"owner_shard", manifest.value("shard_id", std::string{})},
            {"owner_version", version},
        }},
    };
    try {
        if (!registrar(adapter_id, gguf_path, custom_metadata, error)) {
            return false;
        }
    } catch (const std::exception& exception) {
        error = "replicated adapter registrar threw: " +
            std::string(exception.what());
        return false;
    } catch (...) {
        error =
            "replicated adapter registrar threw a non-standard exception";
        return false;
    }

    const auto now = Clock::now();
    AdapterMetadata metadata;
    metadata.adapter_id = adapter_id;
    metadata.version = version_name;
    metadata.base_model = base_name;
    metadata.description = "Raft-replicated AdaLoRA adapter";
    metadata.created_at = now;
    metadata.updated_at = now;
    metadata.custom_metadata = custom_metadata;
    metadata.checksum = serving_sha;

    AdapterInfo info;
    info.adapter_id = adapter_id;
    info.version = version_name;
    info.base_model = base_name;
    info.description = metadata.description;
    info.is_loaded = false;
    info.metadata = metadata;

    {
        std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
        const auto existing = impl_->adapters.find(adapter_id);
        if (!impl_->pending_new_adapters.contains(adapter_id) &&
            existing != impl_->adapters.end()) {
            impl_->pending_previous_adapters[adapter_id] = existing->second;
        }
        impl_->pending_new_adapters.insert(adapter_id);
        impl_->adapters[adapter_id] = info;
    }

    return true;
}

bool LoRAOrchestrator::admitReplicatedAdapter(
    const std::string& adapter_id,
    std::string& error) {
    json event_payload{{"replicated", true}, {"raft_active", true}};
    {
        std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
        const auto it = impl_->adapters.find(adapter_id);
        if (it == impl_->adapters.end()) {
            error = "replicated adapter registry entry is missing";
            return false;
        }
        auto& versions = impl_->versions[adapter_id];
        const auto version = it->second.metadata.version;
        const auto version_exists =
            std::find(versions.begin(), versions.end(), version) !=
            versions.end();
        if (!version_exists) {
            versions.reserve(versions.size() + 1U);
            versions.push_back(version);
        }
        it->second.is_loaded = true;
        it->second.metadata.custom_metadata[
            "themis.raft.activation_pending"] = false;
        if (!impl_->pending_new_adapters.contains(adapter_id) ||
            !impl_->lora_manager ||
            !impl_->lora_manager->admitLoRA(adapter_id)) {
            if (!version_exists && !versions.empty()) {
                versions.pop_back();
            }
            it->second.is_loaded = false;
            it->second.metadata.custom_metadata[
                "themis.raft.activation_pending"] = true;
            error = "replicated adapter is not loaded for Raft admission";
            return false;
        }
        impl_->pending_previous_adapters.erase(adapter_id);
        impl_->pending_new_adapters.erase(adapter_id);
    }
    impl_->fire(EventType::AdapterLoaded, adapter_id, event_payload);
    error.clear();
    return true;
}

bool LoRAOrchestrator::rollbackReplicatedAdapter(
    const std::string& adapter_id,
    std::string& error) {
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    if (!impl_->lora_manager ||
        (!impl_->lora_manager->discardStagedLoRA(adapter_id) &&
         !impl_->lora_manager->getLoRAInfo(adapter_id).has_value())) {
        error = "replicated staged runtime adapter is unavailable";
        return false;
    }
    const auto previous =
        impl_->pending_previous_adapters.find(adapter_id);
    if (previous != impl_->pending_previous_adapters.end()) {
        impl_->adapters[adapter_id] = previous->second;
        impl_->pending_previous_adapters.erase(previous);
    } else {
        impl_->adapters.erase(adapter_id);
    }
    impl_->pending_new_adapters.erase(adapter_id);
    error.clear();
    return true;
}

void LoRAOrchestrator::setMultiLoRAManager(std::shared_ptr<MultiLoRAManager> manager) {
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    impl_->lora_manager = manager;
    if (!manager) {
        impl_->registrar = nullptr;
        return;
    }
    impl_->installHotLoadVerifier(manager);
    const std::string configured_base = impl_->config.training.base_model_gguf;
    std::weak_ptr<MultiLoRAManager> weak = manager;
    impl_->registrar = [weak, configured_base](const std::string& adapter_id,
                                               const std::string& gguf_path,
                                               const json& adapter_metadata,
                                               std::string& error) {
        auto mgr = weak.lock();
        if (!mgr) {
            error = "MultiLoRAManager no longer available";
            return false;
        }
        const std::string base = adapter_metadata.value("themis.base_model.gguf", configured_base);
        const bool staged =
            adapter_metadata.value("themis.raft.activation_pending", false);
        if (const auto current = mgr->getLoRAInfo(adapter_id)) {
            if (current->path == gguf_path && current->base_model == base) {
                return true;
            }
            if (!staged &&
                !mgr->unloadLoRA(adapter_id, /*force=*/true)) {
                error =
                    "MultiLoRAManager could not unload the previous adapter version " +
                    adapter_id;
                return false;
            }
        }
        const bool loaded = staged
            ? mgr->loadLoRAStaged(adapter_id, gguf_path, base)
            : mgr->loadLoRA(adapter_id, gguf_path, base);
        if (!loaded) {
            error = staged
                ? "MultiLoRAManager::loadLoRAStaged failed for " + gguf_path
                : "MultiLoRAManager::loadLoRA failed for " + gguf_path;
            return false;
        }
        return true;
    };
}

void LoRAOrchestrator::setAdapterConverter(AdapterConverter converter) {
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    impl_->converter = std::move(converter);
}

void LoRAOrchestrator::setTrainingSnapshotReader(std::shared_ptr<TrainingSnapshotReader> reader) {
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    impl_->snapshot_reader = std::move(reader);
}

void LoRAOrchestrator::setAdapterSigner(std::shared_ptr<AdapterProvenanceSigner> signer) {
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    impl_->signer = std::move(signer);
}

void LoRAOrchestrator::setAdapterProvenanceVerifier(std::shared_ptr<AdapterProvenanceVerifier> verifier) {
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    impl_->verifier = std::move(verifier);
    impl_->installHotLoadVerifier(impl_->lora_manager);
}

void LoRAOrchestrator::setAdapterSignaturePolicy(const AdapterSignaturePolicy& policy) {
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    impl_->signature_policy = policy;
    impl_->installHotLoadVerifier(impl_->lora_manager);
}

AdapterSignaturePolicy LoRAOrchestrator::getAdapterSignaturePolicy() const {
    std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
    return impl_->signature_policy;
}

bool LoRAOrchestrator::releaseSnapshotPin(const std::string& lease_id) {
    std::shared_ptr<TrainingSnapshotReader> reader;
    {
        std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
        reader = impl_->snapshot_reader;
    }
    return reader && reader->releasePin(lease_id);
}

namespace {
/// Convert snapshot rows into TrainingData (same rules as the AQL dataset path).
DatasetLoadResult snapshotRowsToData(const TrainingSnapshotRead& snap) {
    return LoRADatasetLoader::fromRows(snap.rows, snap.fingerprint.collection,
                                       static_cast<std::size_t>(snap.fingerprint.record_count));
}

json snapshotJobMetadata(const TrainingSnapshotFingerprint& fp, const std::optional<std::string>& lease) {
    json j = {{"collection", fp.collection},
              {"hlc_ts", fp.hlc_ts},
              {"record_count", fp.record_count},
              {"merkle_root", fp.merkle_root},
              {"query_sha256", fp.query_sha256},
              {"pinned", fp.pinned}};
    if (lease) {
        j["snapshot_lease_id"] = *lease;
    }
    return j;
}
} // namespace

std::string LoRAOrchestrator::createAdapterFromSnapshot(
    const std::string& adapter_id,
    const std::string& tenant_id,
    const std::string& collection,
    std::size_t limit,
    const std::optional<LoRAHyperparameters>& hyperparameters,
    bool async) {
    json md = {{"operation", "create_from_snapshot"}, {"collection", collection}};
    if (!isValidAdapterId(adapter_id)) {
        return impl_->rejectJob(adapter_id, "invalid adapter_id", md);
    }
    std::shared_ptr<TrainingSnapshotReader> reader;
    TrainingDefaults defaults;
    {
        std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
        reader = impl_->snapshot_reader;
        defaults = impl_->config.training;
    }
    if (!reader) {
        return impl_->rejectJob(adapter_id, "no training snapshot reader configured", md);
    }
    if (tenant_id.empty() || tenant_id != reader->tenantId()) {
        return impl_->rejectJob(adapter_id, "training snapshot tenant mismatch", md);
    }
    SnapshotSelector sel;
    sel.tenant_id = tenant_id;
    sel.collection = collection;
    sel.limit = limit;
    TrainingSnapshotRead snap =
        reader->capture(sel, defaults.seed, defaults.holdout_fraction, "lora:" + adapter_id);
    if (!snap.ok) {
        if (snap.lease_id) md["snapshot_unreleased_lease_id"] = *snap.lease_id;
        return impl_->rejectJob(adapter_id, "training snapshot capture failed: " + snap.error, md);
    }
    if (!snap.lease_id) {
        return impl_->rejectJob(adapter_id, "training snapshot requires a retention pin", md);
    }
    if (!snap.lease_durable) {
        md.update(impl_->releaseLease(snap.lease_id, reader));
        return impl_->rejectJob(adapter_id, "training snapshot requires a durable retention pin", md);
    }
    DatasetLoadResult data = snapshotRowsToData(snap);
    const bool snapshot_rows_preserved =
        data.skipped_rows == 0 &&
        static_cast<uint64_t>(data.data.samples.size()) == snap.fingerprint.record_count;
    if (!data.success || !snapshot_rows_preserved) {
        md.update(impl_->releaseLease(snap.lease_id, reader));
        const std::string reason = data.success
            ? "snapshot dataset validation excluded records from the fingerprinted training input"
            : data.error;
        return impl_->rejectJob(adapter_id, "training snapshot unusable: " + reason, md);
    }
    md["snapshot"] = snapshotJobMetadata(snap.fingerprint, snap.lease_id);
    return impl_->submitTraining(adapter_id, data.data, hyperparameters.value_or(LoRAHyperparameters{}),
                                 async, md, &defaults, snap.fingerprint, snap.lease_id, reader);
}

std::string LoRAOrchestrator::regenerateAdapter(
    const std::string& source_adapter_id,
    const RegenerationTarget& target,
    const std::optional<LoRAHyperparameters>& /*hyperparameters*/,
    bool /*async*/) {
    json md = {{"operation", "regenerate"}, {"source_adapter_id", source_adapter_id},
               {"base_model", target.base_model}, {"base_model_gguf", target.base_model_gguf}};
    return impl_->rejectJob(target.adapter_id,
                            "regeneration unavailable: tenant-scoped adapter registry not configured", md);
}

json LoRAOrchestrator::JobInfo::toJSON() const {
    json j;
    j["job_id"] = job_id;
    j["adapter_id"] = adapter_id;
    j["progress"] = progress;
    j["error_message"] = error_message;
    j["type"] = static_cast<int>(type);
    j["status"] = static_cast<int>(status);
    j["started_at"] = std::chrono::duration_cast<std::chrono::seconds>(started_at.time_since_epoch()).count();
    j["updated_at"] = std::chrono::duration_cast<std::chrono::seconds>(updated_at.time_since_epoch()).count();
    j["metadata"] = metadata;
    return j;
}

/**
 * @brief Submit a real training job for a new adapter (see header).
 */
std::string LoRAOrchestrator::createAdapter(
    const std::string& adapter_id,
    const TrainingData& training_data,
    const std::optional<LoRAHyperparameters>& hyperparameters,
    bool async) {
    return impl_->submitTraining(adapter_id, training_data,
                                 hyperparameters.value_or(LoRAHyperparameters{}), async,
                                 json{{"operation", "create"}});
}

/**
 * @brief Create Adapter Batch.
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] datasets Input parameter.
 * @param[in] hyperparameters Input parameter.
 * @param[in] async Input parameter.
 * @return Return value.
 * @details Calls: insert(), end(), begin(), createAdapter().
 */
std::string LoRAOrchestrator::createAdapterBatch(
    const std::string& adapter_id,
    const std::vector<TrainingData>& datasets,
    const std::optional<LoRAHyperparameters>& hyperparameters,
    bool async) {
    TrainingData combined;
    for (const auto& ds : datasets) {
        combined.samples.insert(combined.samples.end(), ds.samples.begin(), ds.samples.end());
        if (!ds.dataset_name.empty()) {
            combined.dataset_name += (combined.dataset_name.empty() ? "" : ",") + ds.dataset_name;
        }
    }
    return createAdapter(adapter_id, combined, hyperparameters, async);
}

/**
 * @brief Import an external safetensors adapter package (see header).
 */
bool LoRAOrchestrator::importAdapter(
    const std::string& adapter_id,
    const std::string& source_path,
    const AdapterMetadata& metadata) {
    const ImportResult r = importAdapterPackage(adapter_id, source_path);
    if (!r.success) {
        spdlog::warn("LoRAOrchestrator::importAdapter('{}') rejected: {}", adapter_id, r.error);
        return false;
    }
    if (!metadata.description.empty()) {
        std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
        auto it = impl_->adapters.find(adapter_id);
        if (it != impl_->adapters.end()) {
            it->second.description = metadata.description;
            it->second.metadata.description = metadata.description;
        }
    }
    return true;
}

LoRAOrchestrator::ImportResult LoRAOrchestrator::importAdapterPackage(
    const std::string& adapter_id,
    const std::string& source_path) {
    ImportResult r;
    if (!isValidAdapterId(adapter_id)) {
        r.error = "invalid adapter_id";
        return r;
    }
    AdapterConverter conv;
    std::shared_ptr<AdapterProvenanceVerifier> verifier;
    bool require_signed_imports = true;
    {
        std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
        conv = impl_->converter;
        verifier = impl_->verifier;
        require_signed_imports = impl_->signature_policy.require_signed_imports;
    }
    if (!conv) {
        r.error = "no safetensors->GGUF converter configured";
        return r;
    }
    const VerifiedPackage pkg = verifyPackage(source_path, adapter_id, impl_->config.training);
    if (!pkg.ok) {
        r.error = pkg.error;
        return r;
    }
    {
        // Provenance: signature over the canonical themis.* payload incl. the
        // (already re-hashed) tensor digest; fail closed per policy.
        const ProvenanceVerification prov = impl_->verifyMetadataProvenance(pkg.inspection.metadata);
        if (!prov.acceptable(require_signed_imports)) {
            r.error = "adapter provenance rejected: " + prov.error;
            return r;
        }
        const bool has_snapshot = std::any_of(
            pkg.inspection.metadata.begin(), pkg.inspection.metadata.end(),
            [](const auto& entry) { return entry.first.rfind("themis.training.snapshot.", 0) == 0; });
        std::string snap_err;
        if (has_snapshot && !TrainingSnapshotFingerprint::fromMetadata(pkg.inspection.metadata, &snap_err)) {
            r.error = "malformed training snapshot metadata: " + snap_err;
            return r;
        }
    }
    {
        std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
        r.version = impl_->reserveVersion(adapter_id);
    }
    StoredArtifact art = storePackage(impl_->config.training.artifact_root, adapter_id, r.version, pkg);
    if (!art.ok) {
        r.error = art.error;
        return r;
    }
    art.gguf = art.version_dir / kStoredGguf;

    TrainingJobResult conv_result;
    try {
        conv_result = conv(art.version_dir.string(), art.adapter_meta, art.gguf.string());
    } catch (const std::exception& e) {
        conv_result = TrainingJobResult{};
        conv_result.error = std::string("converter threw: ") + e.what();
    } catch (...) {
        conv_result = TrainingJobResult{};
        conv_result.error =
            "converter threw a non-standard exception";
    }
    std::error_code ec;
    if (conv_result.success && !conv_result.gguf_adapter_path.empty() &&
        fs::path(conv_result.gguf_adapter_path) != art.gguf) {
        fs::copy_file(conv_result.gguf_adapter_path, art.gguf, fs::copy_options::overwrite_existing, ec);
    }
    if (!conv_result.success || ec) {
        r.error = "GGUF conversion failed: " +
                  (conv_result.error.empty() ? (ec ? ec.message() : std::string("unknown error"))
                                             : conv_result.error);
        fs::remove_all(art.version_dir, ec);
        return r;
    }
    const std::string source_version = metaValue(pkg.inspection.metadata, "themis.adapter.version");
    if (!finalizeArtifact(art, pkg, json{{"import", {{"source_path", source_path},
                                                     {"source_version", source_version}}}},
                          verifier, require_signed_imports)) {
        r.error = art.error;
        return r;
    }

    r.registered = impl_->registerArtifact(adapter_id, art, r.registration_error);
    LoRAHyperparameters hp;
    const std::string rank = metaValue(pkg.inspection.metadata, "themis.adapter.rank");
    const std::string alpha = metaValue(pkg.inspection.metadata, "themis.adapter.alpha");
    try {
        if (!rank.empty()) {
            hp.rank = std::stoi(rank);
        }
        if (!alpha.empty()) {
            hp.alpha = std::stof(alpha);
        }
    } catch (const std::exception&) {
        spdlog::warn("LoRAOrchestrator: non-numeric rank/alpha metadata in imported adapter '{}'", adapter_id);
    }
    std::size_t samples = 0;
    try {
        const std::string s = metaValue(pkg.inspection.metadata, "themis.training.train_samples");
        samples = s.empty() ? 0 : static_cast<std::size_t>(std::stoull(s));
    } catch (const std::exception&) {
        samples = 0;
    }
    impl_->commitAdapter(adapter_id, r.version, art, hp, samples, r.registered, {});
    r.success = true;
    const json payload = {{"version", r.version}, {"registered", r.registered},
                          {"artifact", art.adapter_meta["artifact"]}};
    impl_->fire(EventType::VersionCreated, adapter_id, payload);
    if (r.registered) {
        impl_->fire(EventType::AdapterLoaded, adapter_id, payload);
    }
    return r;
}

std::optional<AdapterInfo> LoRAOrchestrator::getAdapter(const std::string& adapter_id) const {
    std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
    auto it = impl_->adapters.find(adapter_id);
    if (it != impl_->adapters.end()) {
        return it->second;
    }
    return std::nullopt;
}

std::vector<AdapterInfo> LoRAOrchestrator::listAdapters(
    const std::optional<std::string>& filter) const {
    std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
    std::vector<AdapterInfo> out = {};

    out.reserve(impl_->adapters.size());
    for (const auto& kv : impl_->adapters) {
        if (!filter || kv.second.base_model == *filter) {
            out.push_back(kv.second);
        }
    }
    return out;
}

bool LoRAOrchestrator::exists(const std::string& adapter_id) const {
    std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
    return impl_->adapters.count(adapter_id) > 0;
}

bool LoRAOrchestrator::isLoaded(const std::string& adapter_id) const {
    std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
    auto it = impl_->adapters.find(adapter_id);
    return it != impl_->adapters.end() && it->second.is_loaded;
}

std::vector<std::string> LoRAOrchestrator::getVersions(const std::string& adapter_id) const {
    std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
    auto it = impl_->versions.find(adapter_id);
    if (it != impl_->versions.end()) {
        return it->second;
    }
    return {};
}

std::string LoRAOrchestrator::getCurrentVersion(const std::string& adapter_id) const {
    std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
    auto it = impl_->adapters.find(adapter_id);
    if (it != impl_->adapters.end()) {
        return it->second.version;
    }
    return {};
}

std::vector<AdapterInfo> LoRAOrchestrator::searchAdapters(const json& /*criteria*/) const {
    return listAdapters();
}

std::string LoRAOrchestrator::updateAdapter(
    const std::string& adapter_id,
    const TrainingData& training_data,
    bool incremental,
    bool async) {
    const json metadata = {{"operation", "update"}, {"incremental", incremental}};
    if (incremental) {
        return impl_->rejectJob(adapter_id, "incremental warm-start training is unavailable", metadata);
    }
    return impl_->submitTraining(adapter_id, training_data, LoRAHyperparameters{}, async, metadata);
}

/**
 * @brief Update Metadata.
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] metadata Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), push_back().
 */
bool LoRAOrchestrator::updateMetadata(const std::string& adapter_id, const AdapterMetadata& metadata) {
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    auto it = impl_->adapters.find(adapter_id);
    if (it == impl_->adapters.end()) {
        return false;
    }
    it->second.metadata = metadata;
    it->second.version = metadata.version;
    impl_->versions[adapter_id].push_back(metadata.version);
    return true;
}

/**
 * @brief Create Version.
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] description Input parameter.
 * @return Return value.
 * @details Calls: lock(), find(), end(), size(), empty(), std::to_string(), count(), makeAdapterInfo().
 */
std::string LoRAOrchestrator::createVersion(const std::string& adapter_id, const std::string& description) {
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    auto it = impl_->versions.find(adapter_id);
    const size_t next_version = (it != impl_->versions.end()) ? (it->second.size() + 1) : 1;
    const std::string version = description.empty() ? "v" + std::to_string(next_version) : description;

    if (!impl_->adapters.count(adapter_id)) {
        impl_->adapters[adapter_id] = makeAdapterInfo(adapter_id, version);
    }

    impl_->versions[adapter_id].push_back(version);
    impl_->adapters[adapter_id].version = version;
    impl_->adapters[adapter_id].metadata.version = version;
    impl_->adapters[adapter_id].metadata.updated_at = Clock::now();

    return version;
}

/**
 * @brief Switch Version.
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] version Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), std::find(), begin(), Clock::now().
 */
bool LoRAOrchestrator::switchVersion(const std::string& adapter_id, const std::string& version) {
    json metadata;
    AdapterRegistrar registrar;
    fs::path gguf;
    std::string previous_version;
    {
        std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
        const auto it = impl_->adapters.find(adapter_id);
        const auto ver_it = impl_->versions.find(adapter_id);
        if (it == impl_->adapters.end() || ver_it == impl_->versions.end()) {
            return false;
        }

        const auto& versions = ver_it->second;
        if (std::find(versions.begin(), versions.end(), version) == versions.end()) {
            return false;
        }
        const auto version_dir =
            fs::path(impl_->config.training.artifact_root) /
            adapter_id / version;
        gguf = version_dir / "adapter.gguf";
        std::ifstream manifest(version_dir / "adapter.manifest.json");
        if (manifest) {
            try {
                manifest >> metadata;
            } catch (const std::exception&) {
                return false;
            }
        } else {
            metadata = it->second.metadata.custom_metadata;
        }
        metadata["version"] = version;
        registrar = impl_->registrar;
        previous_version = it->second.version;
    }
    if (!registrar || !fs::is_regular_file(gguf)) {
        return false;
    }
    std::string error;
    if (!registrar(adapter_id, gguf.string(), metadata, error)) {
        spdlog::warn("LoRAOrchestrator: cannot switch {} to {}: {}",
                     adapter_id, version, error);
        return false;
    }
    {
        std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
        auto& info = impl_->adapters.at(adapter_id);
        info.version = version;
        info.metadata.version = version;
        info.metadata.updated_at = Clock::now();
        info.metadata.custom_metadata = std::move(metadata);
        if (previous_version != version) {
            info.metadata.custom_metadata["previous_runtime_version"] =
                previous_version;
        }
    }
    return true;
}

LoRAOrchestrator::LoRACanaryDecision LoRAOrchestrator::promoteCanary(
    const std::string& adapter_id,
    const std::string& candidate_version,
    const LoRACanaryObservation& candidate,
    const LoRACanaryObservation& incumbent,
    const LoRACanaryPolicy& policy) {
    auto decision = evaluateLoRACanary(candidate, incumbent, policy);
    json audit = {
        {"candidate_version", candidate_version},
        {"candidate_requests", candidate.request_count},
        {"candidate_errors", candidate.error_count},
        {"candidate_p99_latency_ms", candidate.p99_latency_ms},
        {"candidate_golden_eval_nll", candidate.golden_eval_nll},
        {"incumbent_requests", incumbent.request_count},
        {"incumbent_errors", incumbent.error_count},
        {"incumbent_p99_latency_ms", incumbent.p99_latency_ms},
        {"incumbent_golden_eval_nll", incumbent.golden_eval_nll},
        {"error_rate", decision.observed_error_rate},
        {"latency_regression", decision.latency_regression},
        {"nll_regression", decision.nll_regression},
        {"decision_reason", decision.reason}};
    if (decision.promote) {
        if (!switchVersion(adapter_id, candidate_version)) {
            decision.promote = false;
            decision.reason =
                "canary passed but candidate version could not be activated";
            audit["decision_reason"] = decision.reason;
            audit["rollback_required"] = true;
            impl_->fire(EventType::CanaryRolledBack, adapter_id, audit);
            return decision;
        }
        audit["promoted"] = true;
        impl_->fire(EventType::CanaryPromoted, adapter_id, audit);
        return decision;
    }
    if (!rollback(adapter_id)) {
        decision.reason += "; rollback to incumbent also failed";
        audit["rollback_succeeded"] = false;
    } else {
        audit["rollback_succeeded"] = true;
    }
    audit["decision_reason"] = decision.reason;
    impl_->fire(EventType::CanaryRolledBack, adapter_id, audit);
    return decision;
}

/**
 * @brief Rollback.
 * @param[in] adapter_id Identifier of the adapter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), size(), pop_back(), back(), Clock::now().
 */
bool LoRAOrchestrator::rollback(const std::string& adapter_id) {
    std::string target_version;
    {
        std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
        const auto it = impl_->versions.find(adapter_id);
        if (it == impl_->versions.end() || it->second.size() < 2) {
            return false;
        }
        target_version = it->second[it->second.size() - 2];
    }
    if (!switchVersion(adapter_id, target_version)) {
        return false;
    }
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    auto& versions = impl_->versions.at(adapter_id);
    if (versions.size() >= 2) {
        versions.pop_back();
    }
    return true;
}

/**
 * @brief Delete Adapter.
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] bool Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), erase().
 */
bool LoRAOrchestrator::deleteAdapter(
    const std::string& adapter_id, bool /*delete_all_versions*/) {
    std::shared_ptr<MultiLoRAManager> manager;
    {
        std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
        if (!impl_->adapters.count(adapter_id)) {
            return false;
        }
        manager = impl_->lora_manager;
    }
    if (manager && manager->getLoRAInfo(adapter_id)) {
        if (!manager->unloadLoRA(adapter_id, false)) {
            return false;
        }
    }
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    const size_t removed = impl_->adapters.erase(adapter_id);
    impl_->versions.erase(adapter_id);
    return removed > 0;
}

/**
 * @brief Delete Version.
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] version Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), std::remove(), begin(), erase(), empty(), back().
 */
bool LoRAOrchestrator::deleteVersion(const std::string& adapter_id, const std::string& version) {
    std::shared_ptr<MultiLoRAManager> manager;
    std::string current_version;
    bool exists = false;
    {
        std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
        const auto it = impl_->versions.find(adapter_id);
        if (it == impl_->versions.end()) {
            return false;
        }
        exists = std::find(it->second.begin(), it->second.end(), version) != it->second.end();
        if (!exists) {
            return false;
        }
        if (const auto adapter = impl_->adapters.find(adapter_id);
            adapter != impl_->adapters.end()) {
            current_version = adapter->second.version;
        }
        manager = impl_->lora_manager;
    }
    if (manager && manager->getLoRAInfo(adapter_id) && current_version == version) {
        if (!manager->unloadLoRA(adapter_id, false)) {
            return false;
        }
    }
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    auto it = impl_->versions.find(adapter_id);
    if (it == impl_->versions.end()) {
        return false;
    }
    auto& v = it->second;
    const auto new_end = std::remove(v.begin(), v.end(), version);
    if (new_end == v.end()) {
        return false;
    }
    v.erase(new_end, v.end());
    if (!v.empty()) {
        if (const auto adapter = impl_->adapters.find(adapter_id);
            adapter != impl_->adapters.end()) {
            adapter->second.version = v.back();
            adapter->second.metadata.version = v.back();
        }
    }
    return true;
}

/**
 * @brief Unload Adapter.
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] bool Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end().
 */
bool LoRAOrchestrator::unloadAdapter(const std::string& adapter_id, bool force) {
    std::shared_ptr<MultiLoRAManager> manager;
    {
        std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
        const auto it = impl_->adapters.find(adapter_id);
        if (it == impl_->adapters.end()) {
            return false;
        }
        manager = impl_->lora_manager;
    }

    if (manager && manager->getLoRAInfo(adapter_id)) {
        if (!manager->unloadLoRA(adapter_id, force)) {
            return false;
        }
    }

    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    auto it = impl_->adapters.find(adapter_id);
    if (it == impl_->adapters.end()) {
        return false;
    }
    it->second.is_loaded = false;
    return true;
}

/**
 * @brief Load Adapter.
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] async Input parameter.
 * @return Return value.
 * @details Calls: lock(), count(), makeAdapterInfo(), push_back(), Clock::now(), makeJobId(), submit(), std::move().
 */
std::string LoRAOrchestrator::loadAdapter(const std::string& adapter_id, bool async) {
    AdapterInfo info;
    AdapterRegistrar registrar;
    {
        std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
        const auto adapter = impl_->adapters.find(adapter_id);
        if (adapter == impl_->adapters.end()) {
            return {};
        }
        info = adapter->second;
        registrar = impl_->registrar;
    }

    JobInfo job;
    job.job_id = makeJobId("load");
    job.type = JobType::Loading;
    job.status = JobStatus::Running;
    job.adapter_id = adapter_id;
    job.progress = 0.1f;
    job.started_at = Clock::now();
    job.updated_at = job.started_at;
    {
        std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
        impl_->jobs[job.job_id] = job;
    }

    std::string error;
    bool registered = false;
    const auto& artifact = info.metadata.custom_metadata.find("artifact");
    if (!registrar) {
        error = "no adapter registrar configured";
    } else if (artifact == info.metadata.custom_metadata.end() ||
               !artifact->is_object() ||
               !artifact->contains("gguf_path") ||
               !(*artifact)["gguf_path"].is_string()) {
        error = "adapter has no stored GGUF artifact metadata";
    } else {
        const auto gguf_path = (*artifact)["gguf_path"].get<std::string>();
        std::error_code ec;
        if (gguf_path.empty() ||
            !std::filesystem::is_regular_file(std::filesystem::path(gguf_path), ec) ||
            ec) {
            error = "stored GGUF artifact is missing or is not a regular file";
        } else {
            try {
                registered = registrar(adapter_id, gguf_path,
                                       info.metadata.custom_metadata, error);
            } catch (const std::exception& e) {
                error = std::string("adapter registrar threw: ") + e.what();
                registered = false;
            } catch (...) {
                error =
                    "adapter registrar threw a non-standard exception";
                registered = false;
            }
        }
    }

    {
        std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
        auto job_it = impl_->jobs.find(job.job_id);
        if (job_it != impl_->jobs.end()) {
            job_it->second.status =
                registered ? JobStatus::Completed : JobStatus::Failed;
            job_it->second.progress = 1.0f;
            job_it->second.updated_at = Clock::now();
            job_it->second.error_message = registered ? "" : error;
        }
        auto adapter = impl_->adapters.find(adapter_id);
        if (adapter != impl_->adapters.end()) {
            adapter->second.is_loaded = registered;
            adapter->second.metadata.updated_at = Clock::now();
        }
    }
    (void)async;

    // Emit LOOP_TRIGGER decision record (non-blocking)
    if (impl_->dr_processor) {
        themis::llm::DecisionRecord rec;
        rec.decision_type = "LOOP_TRIGGER";
        rec.component     = "LoRAOrchestrator";
        rec.outcome       = async ? "RUNNING" : "SUCCESS";
        rec.parameters["adapter_id"] = adapter_id;
        rec.parameters["job_id"]     = job.job_id;
        rec.parameters["async"]      = async ? "true" : "false";
        impl_->dr_processor->submit(std::move(rec));
    }

    return job.job_id;
}

std::optional<LoRAOrchestrator::JobInfo> LoRAOrchestrator::getJob(const std::string& job_id) const {
    std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
    auto it = impl_->jobs.find(job_id);
    if (it != impl_->jobs.end()) {
        return it->second;
    }
    return std::nullopt;
}

std::vector<LoRAOrchestrator::JobInfo> LoRAOrchestrator::listJobs(const std::optional<JobStatus>& status) const {
    std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
    std::vector<JobInfo> jobs = {};

    for (const auto& kv : impl_->jobs) {
        if (!status || kv.second.status == *status) {
            jobs.push_back(kv.second);
        }
    }
    return jobs;
}

/**
 * @brief Cancel Job.
 * @param[in] job_id Identifier of the job.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), Clock::now().
 */
bool LoRAOrchestrator::cancelJob(const std::string& job_id) {
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    auto it = impl_->jobs.find(job_id);
    auto flag = impl_->cancel_flags.find(job_id);
    if (it == impl_->jobs.end() || isTerminal(it->second.status) || flag == impl_->cancel_flags.end()) {
        return false;
    }
    flag->second->store(true);
    return true;
}

/**
 * @brief Wait For Job.
 * @param[in] job_id Identifier of the job.
 * @param[in] int Input parameter.
 * @return Return value.
 * @details Calls: lock(), find(), end().
 */
LoRAOrchestrator::JobInfo LoRAOrchestrator::waitForJob(const std::string& job_id, int timeout_seconds) {
    if (timeout_seconds < 0) {
        throw std::invalid_argument("timeout_seconds must not be negative");
    }
    std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
    auto it = impl_->jobs.find(job_id);
    if (it == impl_->jobs.end()) {
        JobInfo missing{};
        missing.job_id = job_id;
        missing.status = JobStatus::Failed;
        missing.error_message = "Job not found";
        return missing;
    }
    if (!isTerminal(it->second.status) && !impl_->waitable_training_jobs.count(job_id)) {
        throw std::logic_error("job has no managed worker to signal completion");
    }
    auto finished = [&] {
        auto current = impl_->jobs.find(job_id);
        return current == impl_->jobs.end() || isTerminal(current->second.status);
    };
    if (timeout_seconds == 0) {
        impl_->job_cv.wait(lock, finished);
    } else {
        impl_->job_cv.wait_for(lock, std::chrono::seconds(timeout_seconds), finished);
    }
    it = impl_->jobs.find(job_id);
    if (it != impl_->jobs.end()) return it->second;
    JobInfo missing{};
    missing.job_id = job_id;
    missing.status = JobStatus::Failed;
    missing.error_message = "Job not found";
    return missing;
}

/**
 * @brief Register Event Callback.
 * @param[in] callback Input parameter.
 * @details Calls: lock(), push_back(), std::move().
 */
void LoRAOrchestrator::registerEventCallback(EventCallback callback) {
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    impl_->callbacks.push_back(std::move(callback));
}

json LoRAOrchestrator::getStats() const {
    std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
    size_t loaded = 0;
    for (const auto& kv : impl_->adapters) {
        if (kv.second.is_loaded) {
            loaded++;
        }
    }

    json stats;
    stats["adapters_total"] = impl_->adapters.size();
    stats["adapters_loaded"] = loaded;
    stats["cache_size"] = impl_->adapters.size();
    stats["jobs"] = impl_->jobs.size();
    return stats;
}

json LoRAOrchestrator::getHealth() const {
    json health;
    health["status"] = impl_->is_initialized.load(std::memory_order_acquire) ? "ok" : "uninitialized";
    health["adapters"] = impl_->adapters.size();
    return health;
}

json LoRAOrchestrator::getMemoryUsage() const {
    std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
    size_t bytes = 0;
    for (const auto& kv : impl_->adapters) {
        bytes += kv.second.memory_bytes;
    }
    json usage;
    usage["bytes"] = bytes;
    usage["megabytes"] = bytes / (1024.0 * 1024.0);
    return usage;
}

bool LoRAOrchestrator::healthCheck() const {
    std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
    return impl_->is_initialized.load(std::memory_order_acquire);
}

/**
 * @brief Clear Cache.
 * @details Calls: lock().
 */
void LoRAOrchestrator::clearCache() {
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    for (auto& kv : impl_->adapters) {
        kv.second.is_loaded = false;
    }
}

/**
 * @brief Get Multi Lo RAManager.
 * @return Pointer to the result.
 * @details Implements getMultiLoRAManager without additional internal calls.
 */
MultiLoRAManager* LoRAOrchestrator::getMultiLoRAManager() {
    return nullptr;
}

void LoRAOrchestrator::enableAdvancedFeatures([[maybe_unused]] bool enable) {
    impl_->advanced_enabled = enable;
}

std::shared_ptr<LoRAStorageService> LoRAOrchestrator::getStorageService() const {
    return impl_->storage_service;
}

std::shared_ptr<AdapterConsistencyChecker> LoRAOrchestrator::getConsistencyChecker() const {
    return impl_->consistency_checker;
}

/**
 * @brief ============================================================================ Provenance, Snapshots, and Audit Log ============================================================================
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] record Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), count(), spdlog::warn(), storeProvenance().
 */

bool LoRAOrchestrator::attachProvenance(const std::string& adapter_id,
                                         const LoRAProvenanceRecord& record) {
    {
        std::shared_lock<std::shared_mutex> lock(impl_->state_mutex);
        if (!impl_->adapters.count(adapter_id)) {
            spdlog::warn("LoRAOrchestrator::attachProvenance: adapter '{}' not registered",
                         adapter_id);
            return false;
        }
    }
    return impl_->provenance_mgr.storeProvenance(adapter_id, record);
}

std::optional<LoRAProvenanceRecord> LoRAOrchestrator::getProvenanceRecord(
    const std::string& adapter_id) const {
    return impl_->provenance_mgr.getProvenance(adapter_id);
}

/**
 * @brief Create Adapter Snapshot.
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] version Input parameter.
 * @param[in] weights_hash Input parameter.
 * @return Return value.
 * @details Calls: getProvenance(), createSnapshot().
 */
AdapterSnapshot LoRAOrchestrator::createAdapterSnapshot(
    const std::string& adapter_id,
    const std::string& version,
    const std::string& weights_hash) {
    // Load current provenance (if any) as the snapshot's provenance
    LoRAProvenanceRecord prov;
    auto opt_prov = impl_->provenance_mgr.getProvenance(adapter_id);
    if (opt_prov) {
      prov = *opt_prov;
    }
    return impl_->provenance_mgr.createSnapshot(adapter_id, version, weights_hash, prov);
}

std::vector<AdapterSnapshot> LoRAOrchestrator::listAdapterSnapshots(
    const std::string& adapter_id) const {
    return impl_->provenance_mgr.listSnapshots(adapter_id);
}

/**
 * @brief Record Inference Audit.
 * @param[in] adapter_id Identifier of the adapter.
 * @param[in] entry Input parameter.
 * @return Return value.
 * @details Calls: appendAuditEntry(), std::move().
 */
InferenceAuditEntry LoRAOrchestrator::recordInferenceAudit(
    const std::string& adapter_id,
    InferenceAuditEntry entry) {
    return impl_->provenance_mgr.appendAuditEntry(adapter_id, std::move(entry));
}

std::vector<InferenceAuditEntry> LoRAOrchestrator::getInferenceAuditLog(
    const std::string& adapter_id) const {
    return impl_->provenance_mgr.getAuditLog(adapter_id);
}

bool LoRAOrchestrator::verifyAuditChain(const std::string& adapter_id) const {
    return impl_->provenance_mgr.verifyAuditChain(adapter_id);
}

LoRAOrchestratorAdapter::LoRAOrchestratorAdapter(
    std::shared_ptr<LoRAOrchestrator> orchestrator)
    : orchestrator_(std::move(orchestrator)) {}

std::string LoRAOrchestratorAdapter::createAdapter(
    const std::string& adapter_id,
    const TrainingData& data,
    const LoRAHyperparameters& params,
    bool async) {
    if (!orchestrator_) {
        return {};
    }
    return orchestrator_->createAdapter(adapter_id, data, params, async);
}

std::optional<LoRAJobInfo> LoRAOrchestratorAdapter::getJob(
    const std::string& job_id) {
    if (!orchestrator_) {
        return std::nullopt;
    }
    const auto job = orchestrator_->getJob(job_id);
    if (!job) {
        return std::nullopt;
    }
    return LoRAJobInfo{job->job_id, job->started_at};
}

bool LoRAOrchestratorAdapter::isLoaded(const std::string& adapter_id) const {
    return orchestrator_ && orchestrator_->isLoaded(adapter_id);
}

void LoRAOrchestratorAdapter::loadAdapter(
    const std::string& adapter_id,
    bool async) {
    if (orchestrator_) {
        (void)orchestrator_->loadAdapter(adapter_id, async);
    }
}

bool LoRAOrchestratorAdapter::verifyAuditChain(
    const std::string& adapter_id) const {
    return orchestrator_ && orchestrator_->verifyAuditChain(adapter_id);
}

std::optional<json> LoRAOrchestratorAdapter::getAdapter(
    const std::string& adapter_id) const {
    if (!orchestrator_) {
        return std::nullopt;
    }
    const auto adapter = orchestrator_->getAdapter(adapter_id);
    if (!adapter) {
        return std::nullopt;
    }
    return adapter->toJSON();
}

std::vector<json> LoRAOrchestratorAdapter::searchAdapters(
    const json& criteria) const {
    if (!orchestrator_) {
        return {};
    }
    std::optional<std::string> base_model;
    if (criteria.is_object() && criteria.contains("base_model") &&
        criteria["base_model"].is_string()) {
        base_model = criteria["base_model"].get<std::string>();
    }
    const auto adapters = orchestrator_->listAdapters(base_model);
    std::vector<json> result;
    result.reserve(adapters.size());
    for (const auto& adapter : adapters) {
        result.push_back(adapter.toJSON());
    }
    return result;
}

std::vector<std::string> LoRAOrchestratorAdapter::getVersions(
    const std::string& adapter_id) const {
    return orchestrator_ ? orchestrator_->getVersions(adapter_id)
                         : std::vector<std::string>{};
}

std::optional<json> LoRAOrchestratorAdapter::getProvenanceRecord(
    const std::string& adapter_id) const {
    if (!orchestrator_) {
        return std::nullopt;
    }
    const auto record = orchestrator_->getProvenanceRecord(adapter_id);
    if (!record) {
        return std::nullopt;
    }
    return record->toJSON();
}

std::vector<json> LoRAOrchestratorAdapter::getInferenceAuditLog(
    const std::string& adapter_id) const {
    if (!orchestrator_) {
        return {};
    }
    const auto entries = orchestrator_->getInferenceAuditLog(adapter_id);
    std::vector<json> result;
    result.reserve(entries.size());
    for (const auto& entry : entries) {
        result.push_back(entry.toJSON());
    }
    return result;
}

std::vector<json> LoRAOrchestratorAdapter::listAdapterSnapshots(
    const std::string& adapter_id) const {
    if (!orchestrator_) {
        return {};
    }
    const auto snapshots = orchestrator_->listAdapterSnapshots(adapter_id);
    std::vector<json> result;
    result.reserve(snapshots.size());
    for (const auto& snapshot : snapshots) {
        result.push_back(snapshot.toJSON());
    }
    return result;
}

/**
 * @brief Set Decision Record Processor.
 * @param[in] processor Input parameter.
 */
void LoRAOrchestrator::setDecisionRecordProcessor(
    std::shared_ptr<themis::llm::DecisionRecordYamlProcessor> processor)
{
    std::unique_lock<std::shared_mutex> lock(impl_->state_mutex);
    impl_->dr_processor = std::move(processor);
}

} // namespace lora
} // namespace llm
} // namespace themis

namespace themis {
namespace llm {

void initializeLoRAOrchestratorFactory() {
    static const std::shared_ptr<lora::LoRAOrchestrator> concrete =
        std::make_shared<lora::LoRAOrchestrator>();
    initializeLoRAOrchestratorFactory(concrete);
}

void initializeLoRAOrchestratorFactory(
    std::shared_ptr<lora::LoRAOrchestrator> orchestrator) {
    if (!orchestrator) {
        registerLoRAOrchestratorFactory(LoRAOrchestratorFactory{});
        return;
    }
    const std::shared_ptr<lora::ILoRAOrchestrator> adapter =
        std::make_shared<lora::LoRAOrchestratorAdapter>(orchestrator);
    registerLoRAOrchestratorFactory([adapter] {
        return adapter;
    });
}

} // namespace llm
} // namespace themis
