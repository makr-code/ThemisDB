/**
 * @file adapter_artifact_preparation.h
 * @brief Prepare local CAS artifact descriptors for a LoRA manifest.
 */
#pragma once

#include "llm/lora_framework/adapter_blob_store.h"
#include "llm/lora_framework/adapter_provenance.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <map>
#include <string>

namespace themis::llm::lora {

/**
 * @brief One finalized local file and its independently supplied digest.
 *
 * The caller owns the file and must protect it from concurrent modification.
 * The digest is an expected byte identity, not proof of artifact admission.
 */
struct AdapterArtifactInput final {
    /** @brief Existing file owned and protected by the caller. */
    std::filesystem::path file;
    /** @brief Expected lowercase whole-file SHA-256. */
    std::string expected_sha256;
};

/**
 * @brief Store serving GGUF and portable safetensors and describe their bytes.
 * @param store Borrowed, live local CAS; its limits and synchronization apply.
 * @param serving Final GGUF file and expected whole-file SHA-256.
 * @param portable Final safetensors file and expected whole-file SHA-256.
 * @return Owned JSON array in manifest order, with CAS-computed sizes, chunk
 *         counts and Merkle roots. It can be passed as `artifacts` to the
 *         existing manifest codec.
 * @throws Propagates validation, quota, I/O and cryptographic failures from
 *         AdapterBlobStore::putFile; allocation can also throw.
 * @note This does not verify formats, signatures, converter equivalence, base
 *       model, training provenance or policy. It neither pins blobs nor
 *       creates a grant, authorizes, proposes, commits, or activates anything.
 *       The first write may persist if the second fails; GC may remove either
 *       blob concurrently or after return. Callers must coordinate retention
 *       and perform all independent admission and authority checks before use.
 *       Calls may run concurrently subject to the store's contract; no
 *       timeout or cancellation is provided.
 */
[[nodiscard]] nlohmann::json prepareAdapterArtifacts(
    AdapterBlobStore& store,
    const AdapterArtifactInput& serving,
    const AdapterArtifactInput& portable);

/** @brief CAS descriptors and verified signed portable metadata, owned by caller. */
struct SignedPortablePreparation final {
    nlohmann::json artifacts;              ///< Ordered CAS-derived descriptors.
    ProvenanceVerification provenance;     ///< Verified signed fields and key id.
};

/** @brief Metadata key carrying the lowercase SHA-256 of portable binding v1. */
inline constexpr const char* kPortableBindingV1Key =
    "themis.adapter.safetensors_binding.v1.sha256";

/**
 * @brief Construct and sign portable binding v1 metadata for a stable file.
 * @param path Caller-owned safetensors file; protect it from modification for
 *        this call and through the subsequent metadata rewrite and verification.
 * @param signer Borrowed provenance signer with an authorized signing backend.
 * @return Owned replacement metadata, including tensor-data digest, binding
 *         digest and provenance signature. This function does not modify the
 *         file; the caller must explicitly use rewriteSafetensorsMetadata().
 * @throws std::runtime_error for unsupported/malformed input, I/O, hashing or
 *         signing failure; allocation and filesystem operations may also throw.
 * @note V1 hashes compact UTF-8 sorted-key JSON with fields `format`
 *       ("themisdb.safetensors.binding.v1"), `metadata` (all metadata except
 *       provenance keys and the binding key itself), `tensors` (name to exact
 *       dtype, shape and data_offsets objects) and `tensor_data_sha256`.
 *       The existing provenance signer signs the binding digest as a themis.*
 *       field. JSON formatting and padding are not signed. The v1 profile
 *       rejects duplicate keys, unknown tensor fields and provenance keys,
 *       limits files to 4 GiB, headers to 8 MiB, tensors to 4096 and rank to
 *       16 and JSON event depth to 7, and supports only the existing
 *       F16/BF16/F32 structural subset. The caller must assess the file and
 *       metadata before signing; this function does not establish trust.
 *       Caller must serialize file access and any `.tmp` rewrite sibling.
 *       Concurrent calls are safe subject to signer and file contracts. No
 *       timeout or cancellation is provided; this does not authorize or publish.
 */
[[nodiscard]] std::map<std::string, std::string> signPortableTensorBindingV1(
    const std::filesystem::path& path,
    const AdapterProvenanceSigner& signer);

/**
 * @brief Verify portable binding v1 and its signature before CAS preparation.
 * @param store Borrowed, live local CAS; its limits and synchronization apply.
 * @param serving Caller-owned serving bytes and expected whole-file digest.
 * @param portable Caller-owned safetensors bytes and expected whole-file digest.
 * @param verifier Borrowed verifier configured by the caller with a trustworthy
 *        signing backend and appropriate trusted keys. Unsigned is never accepted.
 * @return Owned descriptors and verified portable signed fields and key id.
 * @throws std::runtime_error if portable verification is unsigned or invalid;
 *         propagates CAS validation, quota, I/O, crypto and allocation failures.
 * @note Both source paths and their bytes must remain protected from all changes
 *       from entry through return; verification and CAS reopen the files.
 *       Requires the exact v1 profile documented by signPortableTensorBindingV1;
 *       signatures without a correct v1 binding are rejected. The complete
 *       file encoding is not signed: equivalent JSON ordering/padding may vary.
 *       LoRA tensor semantics, GGUF format/bytes and converter equivalence are
 *       not checked or bound by this signature.
 *       Other admission, trusted authority, retention and publication gates
 *       remain mandatory. No grant is created; partial CAS writes and GC apply
 *       as in prepareAdapterArtifacts(). Calls may run concurrently subject to
 *       the borrowed store and verifier contracts. No timeout or cancellation.
 */
[[nodiscard]] SignedPortablePreparation prepareArtifactsWithSignedPortable(
    AdapterBlobStore& store,
    const AdapterArtifactInput& serving,
    const AdapterArtifactInput& portable,
    const AdapterProvenanceVerifier& verifier);

}  // namespace themis::llm::lora
