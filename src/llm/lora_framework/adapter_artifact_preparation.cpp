/**
 * @file adapter_artifact_preparation.cpp
 * @brief Derive manifest artifact descriptors from local CAS writes.
 */
#include "llm/lora_framework/adapter_artifact_preparation.h"
#include "llm/lora_framework/lora_safetensors_package.h"

#include <array>
#include <fstream>
#include <set>
#include <span>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace themis::llm::lora {
namespace {

using Json = nlohmann::json;
constexpr std::uint64_t kMaxPortableFileBytes = 4ULL * 1024 * 1024 * 1024;
constexpr std::uint64_t kMaxPortableHeaderBytes = 8ULL * 1024 * 1024;
constexpr std::size_t kMaxPortableTensors = 4096;
constexpr std::size_t kMaxPortableRank = 16;

struct PortableBinding {
    Json tensors;
    std::map<std::string, std::string> metadata;
    std::string tensor_sha256;
};

[[nodiscard]] bool provenanceKey(const std::string& key) {
    return key.rfind(provenance_keys::kPrefix, 0) == 0;
}

[[nodiscard]] bool knownProvenanceKey(const std::string& key) {
    return key == provenance_keys::kCanonicalJson ||
           key == provenance_keys::kCanonicalSha256 ||
           key == provenance_keys::kSignature ||
           key == provenance_keys::kKeyId ||
           key == provenance_keys::kAlg;
}

// Validate the full header before passing it to the existing parser: the
// latter intentionally does not reject duplicate keys or unknown fields.
[[nodiscard]] PortableBinding inspectPortableBinding(const std::filesystem::path& path) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size < 8 || size > kMaxPortableFileBytes) {
        throw std::runtime_error("portable file size is unavailable or outside v1 bounds");
    }
    std::ifstream in(path, std::ios::binary);
    std::array<unsigned char, 8> prefix{};
    if (!in.read(reinterpret_cast<char*>(prefix.data()), 8)) {
        throw std::runtime_error("cannot read portable header length");
    }
    std::uint64_t length = 0;
    for (int i = 7; i >= 0; --i) {
        length = (length << 8) | prefix[static_cast<std::size_t>(i)];
    }
    if (length == 0 || length > kMaxPortableHeaderBytes || length > size - 8) {
        throw std::runtime_error("portable header length outside v1 bounds");
    }
    std::string text(static_cast<std::size_t>(length), '\0');
    if (!in.read(text.data(), static_cast<std::streamsize>(text.size())) ||
        text.front() != '{') {
        throw std::runtime_error("cannot read portable JSON object header");
    }
    std::array<std::set<std::string>, 10> keys;
    std::size_t tensor_count = 0;
    auto callback = [&keys, &tensor_count](int depth, Json::parse_event_t event, Json& value) {
        if (depth < 0 || depth >= 8) {
            throw std::runtime_error("portable JSON nesting exceeds v1 bounds");
        }
        if (event == Json::parse_event_t::object_start) {
            keys[static_cast<std::size_t>(depth + 1)].clear();
        } else if (event == Json::parse_event_t::key) {
            const auto key = value.get<std::string>();
            if (!keys[static_cast<std::size_t>(depth)].insert(key).second) {
                throw std::runtime_error("duplicate portable JSON key");
            }
            if (depth == 1 && key != "__metadata__" && ++tensor_count > kMaxPortableTensors) {
                throw std::runtime_error("portable tensor count exceeds v1 bounds");
            }
        }
        return true;
    };
    const Json header = Json::parse(text, callback, false);
    if (!header.is_object()) {
        throw std::runtime_error("portable header is not a JSON object");
    }
    PortableBinding result{Json::object(), {}, {}};
    for (auto it = header.begin(); it != header.end(); ++it) {
        if (it.key() == "__metadata__") {
            if (!it->is_object()) throw std::runtime_error("portable metadata is not an object");
            for (auto m = it->begin(); m != it->end(); ++m) {
                if (!m->is_string() || (provenanceKey(m.key()) && !knownProvenanceKey(m.key()))) {
                    throw std::runtime_error("invalid portable metadata field");
                }
                result.metadata.emplace(m.key(), m->get<std::string>());
            }
            continue;
        }
        if (it.key().empty() || !it->is_object() || it->size() != 3 ||
            !it->contains("dtype") || !it->contains("shape") ||
            !it->contains("data_offsets") || !(*it)["shape"].is_array() ||
            (*it)["shape"].size() > kMaxPortableRank) {
            throw std::runtime_error("invalid portable tensor descriptor");
        }
        if (result.tensors.size() >= kMaxPortableTensors) {
            throw std::runtime_error("portable tensor count exceeds v1 bounds");
        }
        result.tensors[it.key()] = *it;
    }
    const auto inspected = SafetensorsPackageValidator::inspectFile(path);
    if (!inspected.valid) {
        throw std::runtime_error("invalid portable structure: " + inspected.error);
    }
    result.tensor_sha256 = SafetensorsPackageValidator::sha256OfTensorData(path, inspected);
    if (result.tensor_sha256.empty()) {
        throw std::runtime_error("cannot hash portable tensor data");
    }
    return result;
}

[[nodiscard]] std::string bindingDigest(
    const PortableBinding& binding, const std::map<std::string, std::string>& metadata) {
    Json signed_metadata = Json::object();
    for (const auto& [key, value] : metadata) {
        if (key != kPortableBindingV1Key && !provenanceKey(key)) {
            signed_metadata[key] = value;
        }
    }
    const Json canonical = {
        {"format", "themisdb.safetensors.binding.v1"},
        {"metadata", std::move(signed_metadata)},
        {"tensor_data_sha256", binding.tensor_sha256},
        {"tensors", binding.tensors},
    };
    const auto bytes = canonical.dump(-1, ' ', false, Json::error_handler_t::strict);
    return AdapterMerkle::toHex(AdapterMerkle::sha256(
        std::as_bytes(std::span(bytes.data(), bytes.size()))));
}

[[nodiscard]] nlohmann::json descriptor(
    const char* role, const char* format, const AdapterBlobStore::Blob& blob) {
    return {
        {"role", role},
        {"format", format},
        {"sha256", blob.sha256},
        {"size", blob.size_bytes},
        {"chunk_size", AdapterMerkle::kChunkBytes},
        {"chunk_count", blob.chunk_count},
        {"chunk_merkle_root", AdapterMerkle::toHex(blob.merkle_root)},
    };
}

}  // namespace

std::map<std::string, std::string> signPortableTensorBindingV1(
    const std::filesystem::path& path, const AdapterProvenanceSigner& signer) {
    const auto binding = inspectPortableBinding(path);
    auto metadata = binding.metadata;
    metadata[provenance_keys::kTensorSha256] = binding.tensor_sha256;
    metadata[kPortableBindingV1Key] = bindingDigest(binding, metadata);
    std::string error;
    if (!signer.sign(metadata, &error)) {
        throw std::runtime_error("portable binding signing failed: " + error);
    }
    return metadata;
}

nlohmann::json prepareAdapterArtifacts(
    AdapterBlobStore& store,
    const AdapterArtifactInput& serving,
    const AdapterArtifactInput& portable) {
    const auto serving_blob = store.putFile(serving.file, serving.expected_sha256, "gguf");
    const auto portable_blob =
        store.putFile(portable.file, portable.expected_sha256, "safetensors");
    return nlohmann::json::array({
        descriptor("serving", "gguf", serving_blob),
        descriptor("portable", "safetensors", portable_blob),
    });
}

SignedPortablePreparation prepareArtifactsWithSignedPortable(
    AdapterBlobStore& store,
    const AdapterArtifactInput& serving,
    const AdapterArtifactInput& portable,
    const AdapterProvenanceVerifier& verifier) {
    const auto binding = inspectPortableBinding(portable.file);
    auto provenance = verifier.verifySafetensorsFile(portable.file);
    if (provenance.status != ProvenanceVerification::Status::Verified) {
        throw std::runtime_error("portable provenance rejected: " + provenance.error);
    }
    const auto signed_binding = provenance.signed_fields.find(kPortableBindingV1Key);
    if (signed_binding == provenance.signed_fields.end() ||
        signed_binding->second != bindingDigest(binding, binding.metadata)) {
        throw std::runtime_error("portable binding v1 missing or mismatched");
    }
    return {prepareAdapterArtifacts(store, serving, portable), std::move(provenance)};
}

}  // namespace themis::llm::lora
