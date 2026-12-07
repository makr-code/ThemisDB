#include "llm/lora_framework/adapter_artifact_preparation.h"
#include "llm/lora_framework/lora_safetensors_package.h"
#include "security/signing.h"

#include <gtest/gtest.h>
#include <openssl/evp.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace themis::llm::lora;
namespace fs = std::filesystem;

// Real per-test Ed25519 key; no external key service is needed.
class Ed25519Service final : public themis::SigningService {
public:
    Ed25519Service() {
        std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> ctx(
            EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr), EVP_PKEY_CTX_free);
        EVP_PKEY* key = nullptr;
        if (!ctx || EVP_PKEY_keygen_init(ctx.get()) != 1 ||
            EVP_PKEY_keygen(ctx.get(), &key) != 1) {
            throw std::runtime_error("Ed25519 key generation failed");
        }
        key_.reset(key);
    }

    themis::SigningResult sign(const std::vector<uint8_t>& data,
                               const std::string& id) override {
        themis::SigningResult result;
        std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(
            EVP_MD_CTX_new(), EVP_MD_CTX_free);
        size_t size = 0;
        if (id != "test-key" || !ctx ||
            EVP_DigestSignInit(ctx.get(), nullptr, nullptr, nullptr, key_.get()) != 1 ||
            EVP_DigestSign(ctx.get(), nullptr, &size, data.data(), data.size()) != 1) {
            result.error = "sign initialization failed";
            return result;
        }
        result.signature.resize(size);
        if (EVP_DigestSign(ctx.get(), result.signature.data(), &size,
                           data.data(), data.size()) != 1) {
            result.signature.clear();
            result.error = "sign failed";
            return result;
        }
        result.signature.resize(size);
        result.algorithm = "Ed25519";
        return result;
    }

    bool verify(const std::vector<uint8_t>& data, const std::vector<uint8_t>& sig,
                const std::string& id) override {
        std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(
            EVP_MD_CTX_new(), EVP_MD_CTX_free);
        return id == "test-key" && ctx &&
            EVP_DigestVerifyInit(ctx.get(), nullptr, nullptr, nullptr, key_.get()) == 1 &&
            EVP_DigestVerify(ctx.get(), sig.data(), sig.size(), data.data(), data.size()) == 1;
    }
private:
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key_{nullptr, EVP_PKEY_free};
};

std::string hash(const std::string& data) {
    return AdapterMerkle::toHex(AdapterMerkle::sha256(
        std::as_bytes(std::span(data.data(), data.size()))));
}

class SignedPortablePreparationTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic<unsigned> counter{0};
        root = fs::temp_directory_path() /
            ("themis-signed-portable-" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
             "-" + std::to_string(counter.fetch_add(1)));
        fs::create_directories(root);
        service = std::make_shared<Ed25519Service>();
        verifier = std::make_unique<AdapterProvenanceVerifier>(
            service, std::set<std::string>{"test-key"});
        metadata[provenance_keys::kTensorSha256] = hash(data);
        metadata["themis.adapter.id"] = "adapter-a";
        metadata["format"] = "pt";
        AdapterProvenanceSigner signer(service, "test-key");
        const auto initial = portableFile(metadata, data);
        metadata = signPortableTensorBindingV1(initial.file, signer);
        std::string error;
        ASSERT_TRUE(rewriteSafetensorsMetadata(initial.file, metadata, &error)) << error;
        ASSERT_EQ(verifier->verifySafetensorsFile(initial.file).status,
                  ProvenanceVerification::Status::Verified);
        serving = write("serving.gguf", "not a verified GGUF");
    }

    void TearDown() override {
        std::error_code ec;
        fs::remove_all(root, ec);
    }

    AdapterArtifactInput write(const char* name, const std::string& bytes) {
        const auto path = root / name;
        std::ofstream out(path, std::ios::binary);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        out.close();
        if (!out) throw std::runtime_error("test file write failed");
        return {path, hash(bytes)};
    }

    AdapterArtifactInput portableFile(const std::map<std::string, std::string>& md,
                                      const std::string& tensor,
                                      std::uint64_t end = 8,
                                      const std::string& name = "lora_A.weight",
                                      nlohmann::json shape = nlohmann::json::array({2})) {
        nlohmann::json header = {
            {"__metadata__", md},
            {name, {{"dtype", "F32"}, {"shape", shape},
                    {"data_offsets", {0, end}}}}};
        return rawHeader(header.dump(), tensor);
    }

    AdapterArtifactInput rawHeader(std::string text, const std::string& tensor) {
        while (text.size() % 8) text.push_back(' ');
        std::string bytes(8, '\0');
        const auto size = static_cast<std::uint64_t>(text.size());
        for (int i = 0; i < 8; ++i) bytes[i] = static_cast<char>((size >> (8 * i)) & 0xff);
        return write("portable.safetensors", bytes + text + tensor);
    }

    fs::path root;
    std::shared_ptr<Ed25519Service> service;
    std::unique_ptr<AdapterProvenanceVerifier> verifier;
    std::map<std::string, std::string> metadata;
    const std::string data = std::string("\0\0\x80\x3f\0\0\0\x40", 8);
    AdapterArtifactInput serving;
};

TEST_F(SignedPortablePreparationTest, VerifiesSignedTensorDataAndPreparesRealCas) {
    const auto portable = portableFile(metadata, data);
    AdapterBlobStore store(root / "cas");
    const auto result = prepareArtifactsWithSignedPortable(store, serving, portable, *verifier);
    ASSERT_EQ(result.provenance.status, ProvenanceVerification::Status::Verified);
    EXPECT_EQ(result.provenance.key_id, "test-key");
    EXPECT_EQ(result.provenance.signed_fields.at(provenance_keys::kTensorSha256), hash(data));
    EXPECT_EQ(result.provenance.signed_fields.at(kPortableBindingV1Key).size(), 64U);
    ASSERT_EQ(result.artifacts.size(), 2U);
    EXPECT_EQ(result.artifacts[0]["sha256"], serving.expected_sha256);
    EXPECT_EQ(result.artifacts[1]["sha256"], portable.expected_sha256);
    EXPECT_TRUE(store.publicationGrants().empty());
    std::string received;
    (void)store.fetchChunkToSink(portable.expected_sha256, "safetensors", 0,
        [&received](std::span<const std::byte> bytes) {
            received.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        });
    EXPECT_EQ(hash(received), portable.expected_sha256);
}

TEST_F(SignedPortablePreparationTest, SignsRewritesAndPreparesRealFile) {
    auto portable = portableFile({{"format", "pt"}}, data);
    AdapterProvenanceSigner signer(service, "test-key");
    const auto signed_metadata = signPortableTensorBindingV1(portable.file, signer);
    // Independent SHA-256 vector for the documented compact canonical JSON.
    EXPECT_EQ(signed_metadata.at(kPortableBindingV1Key),
              "3e6bbd4000cf1228dad55eac0f609ac7bba31e927235717b489733fc0f0d605f");
    std::string error;
    ASSERT_TRUE(rewriteSafetensorsMetadata(portable.file, signed_metadata, &error)) << error;
    portable.expected_sha256 = SafetensorsPackageValidator::sha256OfFile(portable.file);
    ASSERT_EQ(portable.expected_sha256.size(), 64U);
    AdapterBlobStore store(root / "cas");
    const auto result = prepareArtifactsWithSignedPortable(store, serving, portable, *verifier);
    EXPECT_EQ(result.artifacts[1]["sha256"], portable.expected_sha256);
}

TEST_F(SignedPortablePreparationTest, RejectsUnsignedAndUntrustedBeforeAnyCasWrite) {
    auto unsigned_md = metadata;
    for (auto it = unsigned_md.begin(); it != unsigned_md.end();) {
        if (it->first.rfind(provenance_keys::kPrefix, 0) == 0) it = unsigned_md.erase(it);
        else ++it;
    }
    AdapterBlobStore store(root / "cas");
    auto portable = portableFile(unsigned_md, data);
    EXPECT_THROW((void)prepareArtifactsWithSignedPortable(store, serving, portable, *verifier),
                 std::runtime_error);
    portable = portableFile(metadata, data);
    AdapterProvenanceVerifier untrusted(service, {"other-key"});
    EXPECT_THROW((void)prepareArtifactsWithSignedPortable(store, serving, portable, untrusted),
                 std::runtime_error);
    AdapterProvenanceVerifier no_service(nullptr, {"test-key"});
    EXPECT_THROW((void)prepareArtifactsWithSignedPortable(store, serving, portable, no_service),
                 std::runtime_error);
    AdapterProvenanceVerifier wrong_key(std::make_shared<Ed25519Service>(), {"test-key"});
    EXPECT_THROW((void)prepareArtifactsWithSignedPortable(store, serving, portable, wrong_key),
                 std::runtime_error);
    EXPECT_THROW((void)store.fetchChunkToSink(serving.expected_sha256, "gguf", 0,
                                             [](std::span<const std::byte>) {}),
                 std::exception);
}

TEST_F(SignedPortablePreparationTest, RejectsMetadataSignatureAndTensorTampering) {
    AdapterBlobStore store(root / "cas");
    auto changed = metadata;
    changed["themis.adapter.id"] = "other";
    auto portable = portableFile(changed, data);
    EXPECT_THROW((void)prepareArtifactsWithSignedPortable(store, serving, portable, *verifier),
                 std::runtime_error);
    changed = metadata;
    auto& sig = changed[provenance_keys::kSignature];
    sig[0] = sig[0] == '0' ? '1' : '0';
    portable = portableFile(changed, data);
    EXPECT_THROW((void)prepareArtifactsWithSignedPortable(store, serving, portable, *verifier),
                 std::runtime_error);
    auto tampered_data = data;
    tampered_data[0] = '\x01';
    portable = portableFile(metadata, tampered_data);
    EXPECT_THROW((void)prepareArtifactsWithSignedPortable(store, serving, portable, *verifier),
                 std::runtime_error);
}

TEST_F(SignedPortablePreparationTest, RejectsMalformedStructureAndMissingFile) {
    AdapterBlobStore store(root / "cas");
    auto portable = portableFile(metadata, data, 7);
    EXPECT_THROW((void)prepareArtifactsWithSignedPortable(store, serving, portable, *verifier),
                 std::runtime_error);
    portable.file = root / "missing";
    EXPECT_THROW((void)prepareArtifactsWithSignedPortable(store, serving, portable, *verifier),
                 std::runtime_error);
}

TEST_F(SignedPortablePreparationTest, EnforcesWholeFileDigestAfterSignatureVerification) {
    auto portable = portableFile(metadata, data);
    portable.expected_sha256 = std::string(64, '0');
    AdapterBlobStore store(root / "cas");
    EXPECT_THROW((void)prepareArtifactsWithSignedPortable(store, serving, portable, *verifier),
                 std::runtime_error);
    // The existing preparation helper can leave the first CAS write behind.
    EXPECT_NO_THROW((void)store.fetchChunkToSink(serving.expected_sha256, "gguf", 0,
                                                [](std::span<const std::byte>) {}));
    EXPECT_TRUE(store.publicationGrants().empty());
}

TEST_F(SignedPortablePreparationTest, RejectsValidTensorNameShapeAndMetadataRewrites) {
    AdapterBlobStore store(root / "cas");
    auto changed = portableFile(metadata, data, 8, "different.weight");
    ASSERT_EQ(verifier->verifySafetensorsFile(changed.file).status,
              ProvenanceVerification::Status::Verified);
    EXPECT_THROW((void)prepareArtifactsWithSignedPortable(store, serving, changed, *verifier),
                 std::runtime_error);
    changed = portableFile(metadata, data, 8, "lora_A.weight",
                           nlohmann::json::array({1, 2}));
    ASSERT_EQ(verifier->verifySafetensorsFile(changed.file).status,
              ProvenanceVerification::Status::Verified);
    EXPECT_THROW((void)prepareArtifactsWithSignedPortable(store, serving, changed, *verifier),
                 std::runtime_error);
    auto changed_metadata = metadata;
    changed_metadata["format"] = "other";
    changed = portableFile(changed_metadata, data);
    ASSERT_EQ(verifier->verifySafetensorsFile(changed.file).status,
              ProvenanceVerification::Status::Verified);
    EXPECT_THROW((void)prepareArtifactsWithSignedPortable(store, serving, changed, *verifier),
                 std::runtime_error);
}

TEST_F(SignedPortablePreparationTest, AcceptsEquivalentHeaderSerialization) {
    const auto text = "{\"lora_A.weight\":{\"shape\":[2], \"dtype\":\"F32\","
                      "\"data_offsets\":[0,8]},\"__metadata__\":" +
                      nlohmann::json(metadata).dump() + "}";
    const auto portable = rawHeader(text, data);
    AdapterBlobStore store(root / "cas");
    EXPECT_NO_THROW((void)prepareArtifactsWithSignedPortable(store, serving, portable, *verifier));
}

TEST_F(SignedPortablePreparationTest, RejectsUnboundSignaturesAndUnknownVersion) {
    auto old = metadata;
    old.erase(kPortableBindingV1Key);
    AdapterProvenanceSigner signer(service, "test-key");
    std::string error;
    ASSERT_TRUE(signer.sign(old, &error)) << error;
    auto portable = portableFile(old, data);
    ASSERT_EQ(verifier->verifySafetensorsFile(portable.file).status,
              ProvenanceVerification::Status::Verified);
    AdapterBlobStore store(root / "cas");
    EXPECT_THROW((void)prepareArtifactsWithSignedPortable(store, serving, portable, *verifier),
                 std::runtime_error);
    old["themis.adapter.safetensors_binding.v2.sha256"] = std::string(64, '0');
    ASSERT_TRUE(signer.sign(old, &error)) << error;
    portable = portableFile(old, data);
    EXPECT_THROW((void)prepareArtifactsWithSignedPortable(store, serving, portable, *verifier),
                 std::runtime_error);
}

TEST_F(SignedPortablePreparationTest, RejectsValidDtypeAndOffsetReassignment) {
    nlohmann::json header = {
        {"__metadata__", nlohmann::json::object()},
        {"a", {{"dtype", "F32"}, {"shape", {1}}, {"data_offsets", {0, 4}}}},
        {"b", {{"dtype", "F32"}, {"shape", {1}}, {"data_offsets", {4, 8}}}}};
    auto portable = rawHeader(header.dump(), data);
    AdapterProvenanceSigner signer(service, "test-key");
    auto signed_md = signPortableTensorBindingV1(portable.file, signer);
    header["__metadata__"] = signed_md;
    portable = rawHeader(header.dump(), data);
    AdapterBlobStore store(root / "cas");
    EXPECT_NO_THROW((void)prepareArtifactsWithSignedPortable(store, serving, portable, *verifier));
    header["a"]["dtype"] = "BF16";
    header["a"]["shape"] = {2};
    portable = rawHeader(header.dump(), data);
    ASSERT_EQ(verifier->verifySafetensorsFile(portable.file).status,
              ProvenanceVerification::Status::Verified);
    EXPECT_THROW((void)prepareArtifactsWithSignedPortable(store, serving, portable, *verifier),
                 std::runtime_error);
    header["a"]["dtype"] = "F32";
    header["a"]["shape"] = {1};
    header["a"]["data_offsets"] = {4, 8};
    header["b"]["data_offsets"] = {0, 4};
    portable = rawHeader(header.dump(), data);
    ASSERT_EQ(verifier->verifySafetensorsFile(portable.file).status,
              ProvenanceVerification::Status::Verified);
    EXPECT_THROW((void)prepareArtifactsWithSignedPortable(store, serving, portable, *verifier),
                 std::runtime_error);
}

TEST_F(SignedPortablePreparationTest, RejectsDuplicateKeysAndUnknownTensorFields) {
    const auto md = nlohmann::json(metadata).dump();
    AdapterBlobStore store(root / "cas");
    const std::string tensor = R"({"dtype":"F32","shape":[2],"data_offsets":[0,8]})";
    for (const auto& text : {
             "{\"__metadata__\":" + md + ",\"x\":" + tensor + ",\"x\":" + tensor + "}",
             "{\"__metadata__\":" + md + ",\"x\":" + tensor + ",\"\\u0078\":" + tensor + "}",
             "{\"__metadata__\":" + md + ",\"x\":{\"dtype\":\"F32\",\"dtype\":\"F32\","
             "\"shape\":[2],\"data_offsets\":[0,8]}}",
             "{\"__metadata__\":{\"format\":\"pt\",\"format\":\"pt\"},\"x\":" + tensor + "}",
             "{\"__metadata__\":" + md + ",\"x\":{\"dtype\":\"F32\",\"shape\":[2],"
             "\"data_offsets\":[0,8],\"extra\":1}}"}) {
        const auto portable = rawHeader(text, data);
        EXPECT_THROW((void)prepareArtifactsWithSignedPortable(store, serving, portable, *verifier),
                     std::runtime_error);
        AdapterProvenanceSigner signer(service, "test-key");
        EXPECT_THROW((void)signPortableTensorBindingV1(portable.file, signer), std::runtime_error);
    }
}

TEST_F(SignedPortablePreparationTest, RejectsHeaderRankAndShapeBounds) {
    AdapterBlobStore store(root / "cas");
    AdapterProvenanceSigner signer(service, "test-key");
    std::string prefix(8, '\0');
    const std::uint64_t too_large = 8ULL * 1024 * 1024 + 1;
    for (int i = 0; i < 8; ++i) prefix[i] = static_cast<char>((too_large >> (8 * i)) & 0xff);
    auto portable = write("portable.safetensors", prefix + std::string(
        static_cast<std::size_t>(too_large), ' '));
    EXPECT_THROW((void)signPortableTensorBindingV1(portable.file, signer), std::runtime_error);
    EXPECT_THROW((void)prepareArtifactsWithSignedPortable(store, serving, portable, *verifier),
                 std::runtime_error);
    portable = portableFile(metadata, data, 8, "x", nlohmann::json::array(
        {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2}));
    EXPECT_THROW((void)signPortableTensorBindingV1(portable.file, signer), std::runtime_error);
    portable = rawHeader("{\"x\":{\"dtype\":\"F32\",\"shape\":[18446744073709551615,2],"
                         "\"data_offsets\":[0,8]}}", data);
    EXPECT_THROW((void)signPortableTensorBindingV1(portable.file, signer), std::runtime_error);
}

TEST_F(SignedPortablePreparationTest, RejectsTensorCountOverLimit) {
    std::string header = "{";
    header.reserve(4 * 1024 * 1024);
    for (unsigned i = 0; i < 4097; ++i) {
        if (i) header += ',';
        header += "\"tensor_" + std::to_string(i) +
            "\":{\"dtype\":\"F32\",\"shape\":[0],\"data_offsets\":[0,0]}";
    }
    header += '}';
    const auto portable = rawHeader(header, {});
    AdapterProvenanceSigner signer(service, "test-key");
    try {
        (void)signPortableTensorBindingV1(portable.file, signer);
        FAIL() << "tensor count above the v1 limit was accepted";
    } catch (const std::runtime_error& error) {
        EXPECT_NE(std::string(error.what()).find("tensor count"), std::string::npos);
    }
}
}  // namespace
