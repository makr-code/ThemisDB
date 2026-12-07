// Focused tests for the job-private portable training handoff.
#include "llm/lora_framework/training_portable_binding.h"
#include "security/signing.h"

#include <gtest/gtest.h>
#include <openssl/evp.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using namespace themis::llm::lora;

// Ephemeral test-only key; the production API receives a configured signer.
class Ed25519TestService final : public themis::SigningService {
public:
    Ed25519TestService() {
        std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> ctx(
            EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr), EVP_PKEY_CTX_free);
        EVP_PKEY* key = nullptr;
        if (!ctx || EVP_PKEY_keygen_init(ctx.get()) != 1 ||
            EVP_PKEY_keygen(ctx.get(), &key) != 1) {
            throw std::runtime_error("test key generation failed");
        }
        key_.reset(key);
    }

    themis::SigningResult sign(const std::vector<uint8_t>& data,
                               const std::string& id) override {
        themis::SigningResult out;
        std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(
            EVP_MD_CTX_new(), EVP_MD_CTX_free);
        std::size_t length = 0;
        if (id != "test-key" || !ctx ||
            EVP_DigestSignInit(ctx.get(), nullptr, nullptr, nullptr, key_.get()) != 1 ||
            EVP_DigestSign(ctx.get(), nullptr, &length, data.data(), data.size()) != 1) {
            out.error = "sign initialization failed";
            return out;
        }
        out.signature.resize(length);
        if (EVP_DigestSign(ctx.get(), out.signature.data(), &length,
                           data.data(), data.size()) != 1) {
            out.signature.clear();
            out.error = "sign failed";
            return out;
        }
        out.signature.resize(length);
        out.algorithm = "Ed25519";
        if (cancel_after_sign) cancel_after_sign->store(true);
        return out;
    }

    bool verify(const std::vector<uint8_t>& data, const std::vector<uint8_t>& signature,
                const std::string& id) override {
        std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(
            EVP_MD_CTX_new(), EVP_MD_CTX_free);
        return id == "test-key" && ctx &&
            EVP_DigestVerifyInit(ctx.get(), nullptr, nullptr, nullptr, key_.get()) == 1 &&
            EVP_DigestVerify(ctx.get(), signature.data(), signature.size(),
                             data.data(), data.size()) == 1;
    }
    std::atomic<bool>* cancel_after_sign = nullptr;
private:
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key_{nullptr, EVP_PKEY_free};
};

class TrainingPortableBindingTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic<unsigned> next{0};
        root = fs::temp_directory_path() /
            ("themis-training-binding-" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
             "-" + std::to_string(next.fetch_add(1)));
        fs::create_directories(root);
        service = std::make_shared<Ed25519TestService>();
        signer = std::make_unique<AdapterProvenanceSigner>(service, "test-key");
        verifier = std::make_unique<AdapterProvenanceVerifier>(service, std::set<std::string>{"test-key"});
        const nlohmann::json header = {
            {"__metadata__", {{"format", "pt"}, {"themis.adapter.method", "adalora"}}},
            {"layer.lora_A", {{"dtype", "F32"}, {"shape", {2}}, {"data_offsets", {0, 8}}}}};
        source = writePortable(header.dump(), std::string("\0\0\x80\x3f\0\0\0\x40", 8));
        result.success = true;
        result.raw_report = {{"safetensors_path", source.string()}};
        stage = root / "signed.safetensors";
    }
    void TearDown() override {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    fs::path writePortable(std::string header, const std::string& data) {
        while (header.size() % 8) header.push_back(' ');
        const auto path = root / "trained.safetensors";
        std::ofstream out(path, std::ios::binary);
        const auto n = static_cast<std::uint64_t>(header.size());
        for (int i = 0; i < 8; ++i) out.put(static_cast<char>((n >> (8 * i)) & 0xff));
        out.write(header.data(), static_cast<std::streamsize>(header.size()));
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        out.close();
        if (!out) throw std::runtime_error("test file write failed");
        return path;
    }
    SignedTrainingPortable finalize() {
        return finalizeTrainingPortableBindingV1(result, root, stage, *signer, *verifier, cancel);
    }
    fs::path root;
    fs::path source;
    fs::path stage;
    TrainingJobResult result;
    std::atomic<bool> cancel{false};
    std::shared_ptr<Ed25519TestService> service;
    std::unique_ptr<AdapterProvenanceSigner> signer;
    std::unique_ptr<AdapterProvenanceVerifier> verifier;
};

TEST_F(TrainingPortableBindingTest, SignsBackendResultWithoutModifyingSourceAndPassesV1CasCheck) {
    const auto original = SafetensorsPackageValidator::sha256OfFile(source);
    const auto signed_file = finalize();
    EXPECT_EQ(SafetensorsPackageValidator::sha256OfFile(source), original);
    EXPECT_EQ(signed_file.path, stage);
    EXPECT_EQ(signed_file.sha256, SafetensorsPackageValidator::sha256OfFile(stage));
    ASSERT_EQ(signed_file.provenance.status, ProvenanceVerification::Status::Verified);
    EXPECT_EQ(signed_file.provenance.signed_fields.at("themis.adapter.method"), "adalora");

    const auto serving = root / "serving.gguf";
    std::ofstream out(serving, std::ios::binary);
    out << "independently unchecked serving bytes";
    out.close();
    AdapterBlobStore store(root / "cas");
    const auto prepared = prepareArtifactsWithSignedPortable(
        store, {serving, SafetensorsPackageValidator::sha256OfFile(serving)},
        {stage, signed_file.sha256}, *verifier);
    EXPECT_EQ(prepared.artifacts[1]["sha256"], signed_file.sha256);
    EXPECT_TRUE(store.publicationGrants().empty());
}

TEST_F(TrainingPortableBindingTest, RejectsFailedMissingAndCancelledResults) {
    result.success = false;
    EXPECT_THROW((void)finalize(), std::invalid_argument);
    result.success = true;
    result.raw_report = {{"safetensors_path", 42}};
    EXPECT_THROW((void)finalize(), std::invalid_argument);
    result.raw_report = {{"safetensors_path", source.string()}};
    cancel = true;
    EXPECT_THROW((void)finalize(), std::runtime_error);
    EXPECT_FALSE(fs::exists(stage));
}

TEST_F(TrainingPortableBindingTest, RejectsOutsidePathsAndPreservesExistingFiles) {
    auto other = root.parent_path() / (root.filename().string() + "-outside");
    fs::create_directories(other);
    const auto outside = other / "outside.safetensors";
    fs::copy_file(source, outside);
    result.raw_report["safetensors_path"] = outside.string();
    EXPECT_THROW((void)finalize(), std::invalid_argument);
    result.raw_report["safetensors_path"] = source.string();
    EXPECT_THROW((void)finalizeTrainingPortableBindingV1(
        result, root, other / "stage", *signer, *verifier, cancel), std::invalid_argument);
    std::ofstream(stage) << "keep";
    EXPECT_THROW((void)finalize(), std::invalid_argument);
    EXPECT_EQ(fs::file_size(stage), 4U);
    fs::remove(stage);
    auto tmp = stage;
    tmp += ".tmp";
    std::ofstream(tmp) << "keep";
    EXPECT_THROW((void)finalize(), std::invalid_argument);
    EXPECT_EQ(fs::file_size(tmp), 4U);
    std::error_code ec;
    fs::remove_all(other, ec);
}

TEST_F(TrainingPortableBindingTest, RejectsUntrustedOrUnavailableKeysAndCleansStage) {
    AdapterProvenanceVerifier untrusted(service, {"other"});
    EXPECT_THROW((void)finalizeTrainingPortableBindingV1(
        result, root, stage, *signer, untrusted, cancel), std::runtime_error);
    EXPECT_FALSE(fs::exists(stage));
    AdapterProvenanceSigner missing(nullptr, "test-key");
    EXPECT_THROW((void)finalizeTrainingPortableBindingV1(
        result, root, stage, missing, *verifier, cancel), std::runtime_error);
    EXPECT_FALSE(fs::exists(stage));
    AdapterProvenanceVerifier wrong_key(std::make_shared<Ed25519TestService>(), {"test-key"});
    EXPECT_THROW((void)finalizeTrainingPortableBindingV1(
        result, root, stage, *signer, wrong_key, cancel), std::runtime_error);
    EXPECT_FALSE(fs::exists(stage));
    AdapterProvenanceVerifier missing_verifier(nullptr, {"test-key"});
    EXPECT_THROW((void)finalizeTrainingPortableBindingV1(
        result, root, stage, *signer, missing_verifier, cancel), std::runtime_error);
    EXPECT_FALSE(fs::exists(stage));
    EXPECT_TRUE(fs::exists(source));
}

TEST_F(TrainingPortableBindingTest, CancellationAfterSigningRemovesStage) {
    service->cancel_after_sign = &cancel;
    EXPECT_THROW((void)finalize(), std::runtime_error);
    EXPECT_FALSE(fs::exists(stage));
    EXPECT_FALSE(fs::exists(stage.string() + ".tmp"));
    EXPECT_TRUE(fs::exists(source));
}

TEST_F(TrainingPortableBindingTest, RejectsMalformedPortableAndCleansStage) {
    source = writePortable(
        R"({"x":{"dtype":"F32","dtype":"F32","shape":[2],"data_offsets":[0,8]}})",
        std::string(8, '\0'));
    EXPECT_THROW((void)finalize(), std::runtime_error);
    EXPECT_FALSE(fs::exists(stage));
    EXPECT_TRUE(fs::exists(source));
}
}  // namespace
