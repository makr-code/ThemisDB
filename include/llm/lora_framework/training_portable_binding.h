/**
 * @file training_portable_binding.h
 * @brief Job-private signing of a training backend's portable artifact.
 */
#pragma once

#include "llm/lora_framework/adapter_artifact_preparation.h"
#include "llm/lora_framework/lora_safetensors_package.h"
#include "llm/lora_framework/lora_training_backend.h"

#include <atomic>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace themis::llm::lora {

/** @brief A job-private signed portable file and its verified provenance. */
struct SignedTrainingPortable final {
    std::filesystem::path path;       ///< Caller-owned staged file.
    std::string sha256;               ///< Lowercase whole-file SHA-256.
    ProvenanceVerification provenance;///< Self-verified signed metadata.
};

namespace detail {
inline bool pathWithin(const std::filesystem::path& path,
                       const std::filesystem::path& root) {
    auto p = path.begin();
    for (auto r = root.begin(); r != root.end(); ++r, ++p) {
        if (p == path.end() || *p != *r) return false;
    }
    return true;
}

inline bool pathEntryExists(const std::filesystem::path& path) {
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(path, ec);
    if (ec && ec != std::errc::no_such_file_or_directory) {
        throw std::filesystem::filesystem_error("cannot inspect staging path", path, ec);
    }
    return status.type() != std::filesystem::file_type::not_found;
}
}  // namespace detail

/**
 * @brief Stage, sign and self-check the portable output of a completed job.
 * @param result Successful backend result containing string-valued
 *        `raw_report.safetensors_path` inside @p job_root; failed or incomplete
 *        results are rejected, without examining a serving GGUF.
 * @param job_root Existing job-private directory owned and protected by caller.
 * @param staged_path New destination within that directory, with an explicit
 *        existing parent; neither it nor its `.tmp` sibling may exist. The
 *        source and destination must differ.
 * @param signer Borrowed authorized signer; signs twice to recompute the binding
 *        independently after metadata rewrite.
 * @param verifier Borrowed verifier configured with trustworthy keys.
 * @param cancel Caller-owned cancellation flag, polled at operation boundaries.
 * @return Owned result identifying the signed staged file; caller owns its
 *         lifecycle and must continue to protect it until independent admission.
 * @throws std::exception on failed/cancelled job, containment, format, signing,
 *         self-verification, I/O or cleanup failure. No pre-existing file is
 *         deliberately overwritten. On failure, removal of created staging
 *         files is attempted; a cleanup error is reported to the caller.
 * @note Callers must exclusively control the root, source, destination and
 *       temporary sibling against writes, renames, links and reads throughout;
 *       canonical path checks alone do not provide that protection. This
 *       function signs existing metadata, not trusted tenant/snapshot claims;
 *       callers must establish those independently before signing. It does not
 *       verify GGUF, conversion equality, CAS retention, authorization, publish
 *       or activate. Success is not admission. No deadline is provided and
 *       blocking I/O, hashing and signing are not interruptible. Concurrent
 *       calls require distinct protected files and thread-safe signer/verifier.
 */
[[nodiscard]] inline SignedTrainingPortable finalizeTrainingPortableBindingV1(
    const TrainingJobResult& result,
    const std::filesystem::path& job_root,
    const std::filesystem::path& staged_path,
    const AdapterProvenanceSigner& signer,
    const AdapterProvenanceVerifier& verifier,
    const std::atomic<bool>& cancel) {
    namespace fs = std::filesystem;
    const auto check_cancel = [&cancel] {
        if (cancel.load()) throw std::runtime_error("portable signing cancelled");
    };
    check_cancel();
    if (!result.success || !result.error.empty() || !result.raw_report.is_object()) {
        throw std::invalid_argument("training result is not successful");
    }
    const auto source_it = result.raw_report.find("safetensors_path");
    if (source_it == result.raw_report.end() || !source_it->is_string() ||
        source_it->get_ref<const std::string&>().empty()) {
        throw std::invalid_argument("training result lacks portable artifact path");
    }
    if (job_root.empty() || staged_path.empty() || staged_path.filename().empty() ||
        staged_path.filename() == "." || staged_path.filename() == "..") {
        throw std::invalid_argument("invalid job root or staging path");
    }
    const auto root = fs::canonical(job_root);
    if (!fs::is_directory(root)) throw std::invalid_argument("job root is not a directory");
    const auto source = fs::canonical(fs::path(source_it->get<std::string>()));
    const auto stage_parent = fs::canonical(staged_path.parent_path());
    const auto stage = stage_parent / staged_path.filename();
    auto temporary = stage;
    temporary += ".tmp";
    if (!detail::pathWithin(source, root) || !detail::pathWithin(stage_parent, root) ||
        !fs::is_regular_file(source) || source == stage) {
        throw std::invalid_argument("portable artifact or staging path is outside the job root");
    }
    if (detail::pathEntryExists(stage) || detail::pathEntryExists(temporary)) {
        throw std::invalid_argument("portable staging path or temporary sibling already exists");
    }

    // The exclusive job-root contract makes cleanup of our own paths safe.
    try {
        fs::copy_file(source, stage, fs::copy_options::none);
        check_cancel();
        const auto metadata = signPortableTensorBindingV1(stage, signer);
        check_cancel();
        std::string error;
        if (!rewriteSafetensorsMetadata(stage, metadata, &error)) {
            throw std::runtime_error("portable metadata rewrite failed: " + error);
        }
        check_cancel();
        const auto inspection = SafetensorsPackageValidator::inspectFile(stage);
        if (!inspection.valid || inspection.metadata != metadata) {
            throw std::runtime_error("portable metadata self-check failed");
        }
        check_cancel();
        auto provenance = verifier.verifySafetensorsFile(stage);
        if (provenance.status != ProvenanceVerification::Status::Verified) {
            throw std::runtime_error("portable signature self-check failed: " + provenance.error);
        }
        check_cancel();
        const auto rechecked = signPortableTensorBindingV1(stage, signer);
        if (rechecked.at(kPortableBindingV1Key) != metadata.at(kPortableBindingV1Key)) {
            throw std::runtime_error("portable binding changed during rewrite");
        }
        check_cancel();
        const auto sha256 = SafetensorsPackageValidator::sha256OfFile(stage);
        if (sha256.empty()) throw std::runtime_error("cannot hash signed portable file");
        check_cancel();
        return {stage, sha256, std::move(provenance)};
    } catch (...) {
        std::error_code stage_error;
        std::error_code temp_error;
        fs::remove(stage, stage_error);
        fs::remove(temporary, temp_error);
        if (stage_error || temp_error) {
            throw std::runtime_error(
                "portable signing failed and staging cleanup failed: " +
                (stage_error ? stage_error.message() : temp_error.message()));
        }
        throw;
    }
}

}  // namespace themis::llm::lora
