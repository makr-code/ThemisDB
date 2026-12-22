#include <gtest/gtest.h>

#include "acceleration/compute_backend.h"
#include "acceleration/plugin_loader.h"
#include "acceleration/plugin_security.h"

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <stdexcept>
#include <sstream>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#include <sys/stat.h>
#endif

namespace {

using namespace themis::acceleration;
namespace fs = std::filesystem;

struct TestSigner {
    std::string certificatePem;
    std::string privateKeyPem;
    std::string fingerprint;

    TestSigner() {
        std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> context(
            EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, nullptr), EVP_PKEY_CTX_free);
        if (!context || EVP_PKEY_keygen_init(context.get()) <= 0 ||
            EVP_PKEY_CTX_set_rsa_keygen_bits(context.get(), 2048) <= 0) {
            throw std::runtime_error("Could not initialize test signing key");
        }
        EVP_PKEY* rawKey = nullptr;
        if (EVP_PKEY_keygen(context.get(), &rawKey) <= 0) {
            throw std::runtime_error("Could not generate test signing key");
        }
        std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(rawKey, EVP_PKEY_free);

        std::unique_ptr<X509, decltype(&X509_free)> certificate(X509_new(), X509_free);
        if (!certificate || X509_set_version(certificate.get(), 2) != 1 ||
            ASN1_INTEGER_set(X509_get_serialNumber(certificate.get()), 1) != 1 ||
            !X509_gmtime_adj(X509_get_notBefore(certificate.get()), -60) ||
            !X509_gmtime_adj(X509_get_notAfter(certificate.get()), 31536000L) ||
            X509_set_pubkey(certificate.get(), key.get()) != 1) {
            throw std::runtime_error("Could not initialize test certificate");
        }
        X509_NAME* subject = X509_get_subject_name(certificate.get());
        static constexpr unsigned char country[] = "US";
        static constexpr unsigned char organization[] = "ThemisDB Test";
        static constexpr unsigned char commonName[] = "Plugin Admission Test";
        if (X509_NAME_add_entry_by_txt(subject, "C", MBSTRING_ASC, country, -1, -1, 0) != 1 ||
            X509_NAME_add_entry_by_txt(subject, "O", MBSTRING_ASC, organization, -1, -1, 0) != 1 ||
            X509_NAME_add_entry_by_txt(subject, "CN", MBSTRING_ASC, commonName, -1, -1, 0) != 1 ||
            X509_set_issuer_name(certificate.get(), subject) != 1 ||
            X509_sign(certificate.get(), key.get(), EVP_sha256()) <= 0) {
            throw std::runtime_error("Could not sign test certificate");
        }

        std::unique_ptr<BIO, decltype(&BIO_free)> certificateBio(BIO_new(BIO_s_mem()), BIO_free);
        std::unique_ptr<BIO, decltype(&BIO_free)> keyBio(BIO_new(BIO_s_mem()), BIO_free);
        if (!certificateBio || !keyBio ||
            PEM_write_bio_X509(certificateBio.get(), certificate.get()) != 1 ||
            PEM_write_bio_PrivateKey(keyBio.get(), key.get(), nullptr, nullptr, 0, nullptr, nullptr) != 1) {
            throw std::runtime_error("Could not serialize test signer");
        }
        BUF_MEM* certificateData = nullptr;
        BUF_MEM* keyData = nullptr;
        BIO_get_mem_ptr(certificateBio.get(), &certificateData);
        BIO_get_mem_ptr(keyBio.get(), &keyData);
        certificatePem.assign(certificateData->data, certificateData->length);
        privateKeyPem.assign(keyData->data, keyData->length);

        unsigned char digest[EVP_MAX_MD_SIZE]{};
        unsigned int digestLength = 0;
        if (X509_digest(certificate.get(), EVP_sha256(), digest, &digestLength) != 1) {
            throw std::runtime_error("Could not fingerprint test signer");
        }
        std::ostringstream hex;
        hex << std::hex << std::setfill('0');
        for (unsigned int i = 0; i < digestLength; ++i) {
            hex << std::setw(2) << static_cast<unsigned int>(digest[i]);
        }
        fingerprint = hex.str();
    }
};

const TestSigner& signer() {
    static const TestSigner instance;
    return instance;
}

class ScopedSignerPins {
public:
    explicit ScopedSignerPins(const std::string& fingerprint) {
        const char* previous = std::getenv("THEMIS_PLUGIN_TRUSTED_SIGNER_FINGERPRINTS");
        if (previous) {
            hadPrevious_ = true;
            previous_ = previous;
        }
#ifdef _WIN32
        _putenv_s("THEMIS_PLUGIN_TRUSTED_SIGNER_FINGERPRINTS", fingerprint.c_str());
#else
        setenv("THEMIS_PLUGIN_TRUSTED_SIGNER_FINGERPRINTS", fingerprint.c_str(), 1);
#endif
    }

    ~ScopedSignerPins() {
#ifdef _WIN32
        _putenv_s("THEMIS_PLUGIN_TRUSTED_SIGNER_FINGERPRINTS",
                  hadPrevious_ ? previous_.c_str() : "");
#else
        if (hadPrevious_) {
            setenv("THEMIS_PLUGIN_TRUSTED_SIGNER_FINGERPRINTS", previous_.c_str(), 1);
        } else {
            unsetenv("THEMIS_PLUGIN_TRUSTED_SIGNER_FINGERPRINTS");
        }
#endif
    }

private:
    std::string previous_;
    bool hadPrevious_ = false;
};

class TemporaryPluginDirectory {
public:
    TemporaryPluginDirectory() {
        const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = fs::temp_directory_path() /
                ("themis_plugin_admission_" + std::to_string(unique));
        fs::create_directories(path_);
    }
    ~TemporaryPluginDirectory() {
        std::error_code ignored;
        fs::remove_all(path_, ignored);
    }
    const fs::path& path() const { return path_; }

    fs::path copyAndSign(const fs::path& source, const std::string& name) const {
#ifdef _WIN32
        const fs::path destination = path_ / (name + ".dll");
#elif defined(__APPLE__)
        const fs::path destination = path_ / (name + ".dylib");
#else
        const fs::path destination = path_ / (name + ".so");
#endif
        fs::copy_file(source, destination, fs::copy_options::overwrite_existing);
#ifndef _WIN32
        if (::chmod(destination.c_str(), S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH) != 0) {
            throw std::runtime_error("Could not secure test plugin permissions");
        }
#endif
        writeSignatureMetadata(destination);
        return destination;
    }

private:
    static void writeSignatureMetadata(const fs::path& pluginPath) {
        PluginSecurityVerifier verifier(PluginSecurityPolicy{});
        const std::string fileHash = verifier.calculateFileHash(pluginPath.string());
        if (fileHash.empty()) {
            throw std::runtime_error("Could not hash test plugin");
        }
        std::vector<unsigned char> hashBytes;
        hashBytes.reserve(fileHash.size() / 2);
        for (std::size_t offset = 0; offset + 1 < fileHash.size(); offset += 2) {
            hashBytes.push_back(static_cast<unsigned char>(
                std::stoul(fileHash.substr(offset, 2), nullptr, 16)));
        }

        const auto& testSigner = signer();
        std::unique_ptr<BIO, decltype(&BIO_free)> keyBio(
            BIO_new_mem_buf(testSigner.privateKeyPem.data(),
                            static_cast<int>(testSigner.privateKeyPem.size())),
            BIO_free);
        EVP_PKEY* rawKey = PEM_read_bio_PrivateKey(keyBio.get(), nullptr, nullptr, nullptr);
        std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(rawKey, EVP_PKEY_free);
        std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(
            EVP_MD_CTX_new(), EVP_MD_CTX_free);
        if (!key || !context ||
            EVP_DigestSignInit(context.get(), nullptr, EVP_sha256(), nullptr, key.get()) != 1) {
            throw std::runtime_error("Could not initialize test plugin signature");
        }
        std::size_t signatureSize = 0;
        if (EVP_DigestSign(context.get(), nullptr, &signatureSize,
                           hashBytes.data(), hashBytes.size()) != 1) {
            throw std::runtime_error("Could not size test plugin signature");
        }
        std::vector<unsigned char> signature(signatureSize);
        if (EVP_DigestSign(context.get(), signature.data(), &signatureSize,
                           hashBytes.data(), hashBytes.size()) != 1) {
            throw std::runtime_error("Could not sign test plugin");
        }
        signature.resize(signatureSize);

        std::ostringstream signatureHex;
        signatureHex << std::hex << std::setfill('0');
        for (const auto byte : signature) {
            signatureHex << std::setw(2) << static_cast<unsigned int>(byte);
        }
        nlohmann::json metadata = {
            {"plugin", {{"signature", {
                {"sha256", fileHash},
                {"signature", signatureHex.str()},
                {"certificate", testSigner.certificatePem},
                {"issuer", "CN=ThemisDB Official Plugins, O=ThemisDB, C=DE"}}}}}};
        std::ofstream output(pluginPath.string() + ".json", std::ios::binary);
        output << metadata.dump();
        if (!output) {
            throw std::runtime_error("Could not write test plugin signature metadata");
        }
    }

    fs::path path_;
};

class FixtureControlLibrary {
public:
    using FactoryCounter = std::size_t (*)();
    using BackendCreationCounter = std::size_t (*)();

    explicit FixtureControlLibrary(const fs::path& path) {
#ifdef _WIN32
        handle_ = LoadLibraryA(path.string().c_str());
        if (!handle_) {
            throw std::runtime_error("Could not load synchronization fixture");
        }
        counter_ = reinterpret_cast<FactoryCounter>(
            GetProcAddress(static_cast<HMODULE>(handle_), "GetAdmissionFixtureFactoryCalls"));
        backendCreationCounter_ = reinterpret_cast<BackendCreationCounter>(
            GetProcAddress(static_cast<HMODULE>(handle_), "GetAdmissionFixtureBackendCreations"));
#else
        handle_ = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!handle_) {
            const char* error = dlerror();
            throw std::runtime_error(error ? error : "Could not load synchronization fixture");
        }
        counter_ = reinterpret_cast<FactoryCounter>(dlsym(handle_, "GetAdmissionFixtureFactoryCalls"));
        backendCreationCounter_ = reinterpret_cast<BackendCreationCounter>(
            dlsym(handle_, "GetAdmissionFixtureBackendCreations"));
#endif
        if (!counter_ || !backendCreationCounter_) {
            throw std::runtime_error("Admission fixture counter export is missing");
        }
    }
    ~FixtureControlLibrary() {
#ifdef _WIN32
        if (handle_) FreeLibrary(static_cast<HMODULE>(handle_));
#else
        if (handle_) dlclose(handle_);
#endif
    }
    std::size_t factoryCalls() const { return counter_(); }
    std::size_t backendCreations() const { return backendCreationCounter_(); }

private:
    void* handle_ = nullptr;
    FactoryCounter counter_ = nullptr;
    BackendCreationCounter backendCreationCounter_ = nullptr;
};

class ScopedFactoryPause {
public:
    ScopedFactoryPause(const fs::path& entered, const fs::path& release)
        : entered_(entered.string()), release_(release.string()) {
#ifdef _WIN32
        _putenv_s("THEMIS_PLUGIN_ADMISSION_FACTORY_ENTERED", entered_.c_str());
        _putenv_s("THEMIS_PLUGIN_ADMISSION_FACTORY_RELEASE", release_.c_str());
#else
        setenv("THEMIS_PLUGIN_ADMISSION_FACTORY_ENTERED", entered_.c_str(), 1);
        setenv("THEMIS_PLUGIN_ADMISSION_FACTORY_RELEASE", release_.c_str(), 1);
#endif
    }
    ~ScopedFactoryPause() {
#ifdef _WIN32
        _putenv_s("THEMIS_PLUGIN_ADMISSION_FACTORY_ENTERED", "");
        _putenv_s("THEMIS_PLUGIN_ADMISSION_FACTORY_RELEASE", "");
#else
        unsetenv("THEMIS_PLUGIN_ADMISSION_FACTORY_ENTERED");
        unsetenv("THEMIS_PLUGIN_ADMISSION_FACTORY_RELEASE");
#endif
    }

private:
    std::string entered_;
    std::string release_;
};

} // namespace

TEST(AccelerationPluginAdmission, RepeatedDirectoryScanAdmitsOneBackend) {
    ScopedSignerPins trustedSigner(signer().fingerprint);
    TemporaryPluginDirectory directory;
    const fs::path pluginPath = directory.copyAndSign(
        THEMIS_ADMISSION_FIXTURE_IDEMPOTENT, "themis_accel_admission_idempotent");

    auto& registry = BackendRegistry::instance();
    EXPECT_EQ(registry.loadPlugins(directory.path().string()), 1u);
    // Inspect the counter only after the production loader has verified and
    // admitted the signed library. Opening it first would bypass admission.
    FixtureControlLibrary fixture(pluginPath);
    EXPECT_EQ(fixture.factoryCalls(), 1u);
    EXPECT_EQ(fixture.backendCreations(), 1u);

    EXPECT_EQ(registry.loadPlugins(directory.path().string()), 0u);
    EXPECT_EQ(fixture.factoryCalls(), 1u);
    EXPECT_EQ(fixture.backendCreations(), 1u);
}

TEST(AccelerationPluginAdmission, ConcurrentScanDoesNotHoldRegistryLockDuringFactory) {
    ScopedSignerPins trustedSigner(signer().fingerprint);
    TemporaryPluginDirectory directory;
    directory.copyAndSign(
        THEMIS_ADMISSION_FIXTURE_CONCURRENT, "themis_accel_admission_concurrent");
    const fs::path enteredPath = directory.path() / "factory-entered";
    const fs::path releasePath = directory.path() / "factory-release";
    ScopedFactoryPause pauseFactory(enteredPath, releasePath);
    std::atomic<bool> selectionFinished{false};
    std::atomic<bool> scanFailed{false};
    std::atomic<size_t> scanCount{0};

    auto& registry = BackendRegistry::instance();
    std::thread scanner([&] {
        try {
            scanCount.store(registry.loadPlugins(directory.path().string()),
                            std::memory_order_release);
        } catch (...) {
            scanFailed.store(true, std::memory_order_release);
        }
    });

    const auto factoryDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!fs::exists(enteredPath) &&
           std::chrono::steady_clock::now() < factoryDeadline) {
        std::this_thread::yield();
    }
    const bool entered = fs::exists(enteredPath);

    std::thread selector;
    if (entered) {
        selector = std::thread([&] {
            (void)registry.getBestVectorBackend();
            selectionFinished.store(true, std::memory_order_release);
        });
        const auto selectionDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!selectionFinished.load(std::memory_order_acquire) &&
               std::chrono::steady_clock::now() < selectionDeadline) {
            std::this_thread::yield();
        }
    }
    const bool finishedDuringFactory = selectionFinished.load(std::memory_order_acquire);

    {
        std::ofstream release(releasePath);
        release << "release";
    }
    if (selector.joinable()) {
        selector.join();
    }
    scanner.join();

    EXPECT_TRUE(entered) << "The signed shared-library factory was not entered";
    EXPECT_TRUE(finishedDuringFactory)
        << "Selection must proceed against the current registry while plugin code runs";
    EXPECT_FALSE(scanFailed.load(std::memory_order_acquire));
    EXPECT_EQ(scanCount.load(std::memory_order_acquire), 1u);
}

TEST(AccelerationPluginAdmission, ConflictingSameNameDefinitionIsRejected) {
    TemporaryPluginDirectory directory;
    const fs::path original = directory.copyAndSign(
        THEMIS_ADMISSION_FIXTURE_IDEMPOTENT, "themis_accel_admission_original");
    const fs::path conflict = directory.copyAndSign(
        THEMIS_ADMISSION_FIXTURE_CONFLICT, "themis_accel_admission_conflict");

    PluginLoader loader({signer().fingerprint});
    ASSERT_TRUE(loader.loadPlugin(original.string()));
    EXPECT_FALSE(loader.loadPlugin(conflict.string()));
    EXPECT_EQ(loader.getLoadedPlugins().size(), 1u);
}

namespace {

class RegistryReentrantDestructorBackend final : public IVectorBackend {
public:
    explicit RegistryReentrantDestructorBackend(std::atomic<bool>& observedNull)
        : observedNull_(observedNull) {}
    ~RegistryReentrantDestructorBackend() override {
        observedNull_.store(BackendRegistry::instance().getBestVectorBackend() == nullptr,
                            std::memory_order_release);
    }

    const char* name() const noexcept override { return "RegistryReentrantDestructorBackend"; }
    BackendType type() const noexcept override { return BackendType::CPU; }
    bool isAvailable() const noexcept override { return true; }
    bool initialize() override { return true; }
    void shutdown() override {}
    BackendCapabilities getCapabilities() const override {
        BackendCapabilities capabilities;
        capabilities.supportsVectorOps = true;
        capabilities.supportedPrecisions = PrecisionMode::FP32;
        return capabilities;
    }
    std::vector<float> computeDistances(
        const float*, size_t, size_t, const float*, size_t, bool) override {
        return {};
    }
    std::vector<std::vector<std::pair<uint32_t, float>>> batchKnnSearch(
        const float*, size_t, size_t, const float*, size_t, size_t, bool) override {
        return {};
    }

private:
    std::atomic<bool>& observedNull_;
};

} // namespace

TEST(AccelerationPluginAdmission, ShutdownDestroysDetachedBackendsOutsideRegistryLock) {
    auto& registry = BackendRegistry::instance();
    std::atomic<bool> observedNull{false};
    registry.registerBackend(std::make_unique<RegistryReentrantDestructorBackend>(observedNull));
    registry.shutdownAll();
    EXPECT_TRUE(observedNull.load(std::memory_order_acquire))
        << "Backend destructors must observe the cleared registry without deadlocking";
    EXPECT_EQ(registry.getBestVectorBackend(), nullptr);
}
