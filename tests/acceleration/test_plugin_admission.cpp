#include <gtest/gtest.h>

#include "acceleration/compute_backend.h"
#include "acceleration/plugin_loader.h"
#include "acceleration/plugin_security.h"

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <array>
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
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#else
#include <dlfcn.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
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
    using ReentryCallback = void (*)();
    using SetReentryCallback = void (*)(ReentryCallback);
    using ReentryCalled = bool (*)();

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
        setReentryCallback_ = reinterpret_cast<SetReentryCallback>(
            GetProcAddress(static_cast<HMODULE>(handle_), "SetAdmissionFixtureReentryCallback"));
        reentryCalled_ = reinterpret_cast<ReentryCalled>(
            GetProcAddress(static_cast<HMODULE>(handle_), "GetAdmissionFixtureReentryCalled"));
#else
        handle_ = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!handle_) {
            const char* error = dlerror();
            throw std::runtime_error(error ? error : "Could not load synchronization fixture");
        }
        counter_ = reinterpret_cast<FactoryCounter>(dlsym(handle_, "GetAdmissionFixtureFactoryCalls"));
        backendCreationCounter_ = reinterpret_cast<BackendCreationCounter>(
            dlsym(handle_, "GetAdmissionFixtureBackendCreations"));
        setReentryCallback_ = reinterpret_cast<SetReentryCallback>(
            dlsym(handle_, "SetAdmissionFixtureReentryCallback"));
        reentryCalled_ = reinterpret_cast<ReentryCalled>(
            dlsym(handle_, "GetAdmissionFixtureReentryCalled"));
#endif
        if (!counter_ || !backendCreationCounter_ ||
            !setReentryCallback_ || !reentryCalled_) {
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
    void setReentryCallback(ReentryCallback callback) const { setReentryCallback_(callback); }
    bool reentryCalled() const { return reentryCalled_(); }

private:
    void* handle_ = nullptr;
    FactoryCounter counter_ = nullptr;
    BackendCreationCounter backendCreationCounter_ = nullptr;
    SetReentryCallback setReentryCallback_ = nullptr;
    ReentryCalled reentryCalled_ = nullptr;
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

class ScopedReentryPoint {
public:
    explicit ScopedReentryPoint(const std::string& point) {
        const char* previous = std::getenv("THEMIS_PLUGIN_ADMISSION_REENTRY_POINT");
        if (previous) {
            hadPrevious_ = true;
            previous_ = previous;
        }
#ifdef _WIN32
        _putenv_s("THEMIS_PLUGIN_ADMISSION_REENTRY_POINT", point.c_str());
#else
        setenv("THEMIS_PLUGIN_ADMISSION_REENTRY_POINT", point.c_str(), 1);
#endif
    }
    ~ScopedReentryPoint() {
#ifdef _WIN32
        _putenv_s("THEMIS_PLUGIN_ADMISSION_REENTRY_POINT",
                  hadPrevious_ ? previous_.c_str() : "");
#else
        if (hadPrevious_) {
            setenv("THEMIS_PLUGIN_ADMISSION_REENTRY_POINT", previous_.c_str(), 1);
        } else {
            unsetenv("THEMIS_PLUGIN_ADMISSION_REENTRY_POINT");
        }
#endif
    }

private:
    std::string previous_;
    bool hadPrevious_ = false;
};

class ReentryMarkerBackend final : public IVectorBackend {
public:
    bool isAvailable() const noexcept override {
        availabilityCalls_.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    const char* name() const noexcept override { return "ReentryMarkerBackend"; }
    BackendType type() const noexcept override { return BackendType::CPU; }
    bool initialize() override { return true; }
    void shutdown() override {}
    BackendCapabilities getCapabilities() const override { return {}; }
    std::vector<float> computeDistances(
        const float*, size_t, size_t, const float*, size_t, bool) override {
        return {};
    }
    std::vector<std::vector<std::pair<uint32_t, float>>> batchKnnSearch(
        const float*, size_t, size_t, const float*, size_t, size_t, bool) override {
        return {};
    }
    static std::atomic<size_t> availabilityCalls_;
};

std::atomic<size_t> ReentryMarkerBackend::availabilityCalls_{0};

class RejectedBackendWithReentrantDestructor final : public IVectorBackend {
public:
    ~RejectedBackendWithReentrantDestructor() override {
        BackendRegistry::instance().registerBackend(
            std::make_unique<ReentryMarkerBackend>());
    }

    const char* name() const noexcept override { return "RejectedReentrantDestructor"; }
    BackendType type() const noexcept override { return BackendType::CPU; }
    bool isAvailable() const noexcept override { return false; }
    bool initialize() override { return false; }
    void shutdown() override {}
    BackendCapabilities getCapabilities() const override { return {}; }
    std::vector<float> computeDistances(
        const float*, size_t, size_t, const float*, size_t, bool) override {
        return {};
    }
    std::vector<std::vector<std::pair<uint32_t, float>>> batchKnnSearch(
        const float*, size_t, size_t, const float*, size_t, size_t, bool) override {
        return {};
    }
};

std::atomic<size_t> reentryScanCount{0};
std::atomic<bool> reentryLoadResult{true};
std::atomic<bool> reentryReadCompleted{false};
std::atomic<bool> standaloneRegistryBootstrapped{false};
std::string reentryDirectory;
std::string reentryPluginPath;
PluginLoader* loaderReentryTarget = nullptr;
std::string loaderReentryPath;
std::atomic<bool> loaderReentryResult{false};

void ExerciseRegistryMutationReentry() {
    auto& registry = BackendRegistry::instance();
    (void)registry.getBestVectorBackend();
    reentryReadCompleted.store(true, std::memory_order_release);
    reentryScanCount.store(registry.loadPlugins(reentryDirectory),
                           std::memory_order_release);
    reentryLoadResult.store(registry.loadPlugin(reentryPluginPath),
                            std::memory_order_release);
    registry.registerBackend(std::make_unique<ReentryMarkerBackend>());
    registry.autoDetect();
    registry.initializeRuntime();
    registry.shutdownAll();
}

void ExerciseStandaloneRegistryBootstrap() {
    standaloneRegistryBootstrapped.store(
        BackendRegistry::instance().getBestVectorBackend() != nullptr,
        std::memory_order_release);
}

void ExerciseLoaderMutationReentry() {
    const bool result =
        loaderReentryTarget &&
        loaderReentryTarget->loadPlugin(loaderReentryPath);
    loaderReentryResult.store(result, std::memory_order_release);
}

fs::path currentExecutablePath() {
#ifdef _WIN32
    std::array<char, 32768> buffer{};
    const DWORD size = GetModuleFileNameA(
        nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (size == 0 || size >= buffer.size()) {
        return {};
    }
    return fs::path(std::string(buffer.data(), size));
#elif defined(__APPLE__)
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string buffer(size, '\0');
    if (_NSGetExecutablePath(buffer.data(), &size) != 0) {
        return {};
    }
    return fs::canonical(fs::path(buffer.c_str()));
#else
    std::array<char, 32768> buffer{};
    const auto size =
        ::readlink("/proc/self/exe", buffer.data(), buffer.size() - 1);
    if (size <= 0) {
        return {};
    }
    return fs::path(std::string(buffer.data(), static_cast<size_t>(size)));
#endif
}

} // namespace

TEST(AccelerationPluginAdmission, StandaloneLoaderFactoryBootstrapsRegistryBuiltins) {
    if (!std::getenv("THEMIS_ADMISSION_BOOTSTRAP_CHILD")) {
        const fs::path executable = currentExecutablePath();
        ASSERT_FALSE(executable.empty());
#ifdef _WIN32
        const std::string command =
            "set THEMIS_ADMISSION_BOOTSTRAP_CHILD=1&&\"" +
            executable.string() +
            "\" --gtest_filter=AccelerationPluginAdmission."
            "StandaloneLoaderFactoryBootstrapsRegistryBuiltins "
            "--gtest_brief=1";
#else
        const std::string command =
            "THEMIS_ADMISSION_BOOTSTRAP_CHILD=1 \"" +
            executable.string() +
            "\" --gtest_filter=AccelerationPluginAdmission."
            "StandaloneLoaderFactoryBootstrapsRegistryBuiltins "
            "--gtest_brief=1";
#endif
        EXPECT_EQ(std::system(command.c_str()), 0);
        return;
    }

    ScopedSignerPins trustedSigner(signer().fingerprint);
    TemporaryPluginDirectory directory;
    const fs::path pluginPath = directory.copyAndSign(
        THEMIS_ADMISSION_FIXTURE_REENTRANT,
        "themis_accel_admission_bootstrap");
    FixtureControlLibrary fixture(pluginPath);
    fixture.setReentryCallback(&ExerciseStandaloneRegistryBootstrap);
    standaloneRegistryBootstrapped.store(false, std::memory_order_release);

    PluginLoader loader({signer().fingerprint});
    {
        ScopedReentryPoint configured("factory");
        ASSERT_TRUE(loader.loadPlugin(pluginPath.string()));
    }

    EXPECT_TRUE(fixture.reentryCalled());
    EXPECT_TRUE(standaloneRegistryBootstrapped.load(std::memory_order_acquire))
        << "Registry built-ins must remain registered if a standalone loader "
           "factory is the first access to BackendRegistry";
}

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
    EXPECT_TRUE(registry.loadPlugin(pluginPath.string()));
    EXPECT_EQ(fixture.factoryCalls(), 1u);
    EXPECT_EQ(fixture.backendCreations(), 1u);
}

TEST(AccelerationPluginAdmission, FileHashFailsClosedForUnreadableInput) {
    TemporaryPluginDirectory directory;
    const fs::path unreadablePath = directory.path() / "directory-input";
    ASSERT_TRUE(fs::create_directory(unreadablePath));

    PluginSecurityVerifier verifier(PluginSecurityPolicy{});
    EXPECT_TRUE(verifier.calculateFileHash(unreadablePath.string()).empty());
}

TEST(AccelerationPluginAdmission, StandaloneLoaderFactoryPreservesCpuBackends) {
    if (!std::getenv("THEMIS_ADMISSION_BOOTSTRAP_CPU_CHILD")) {
        const fs::path executable = currentExecutablePath();
        ASSERT_FALSE(executable.empty());
#ifdef _WIN32
        const std::string command =
            "set THEMIS_ADMISSION_BOOTSTRAP_CPU_CHILD=1&&\"" +
            executable.string() +
            "\" --gtest_filter=AccelerationPluginAdmission."
            "StandaloneLoaderFactoryPreservesCpuBackends --gtest_brief=1";
#else
        const std::string command =
            "THEMIS_ADMISSION_BOOTSTRAP_CPU_CHILD=1 \"" +
            executable.string() +
            "\" --gtest_filter=AccelerationPluginAdmission."
            "StandaloneLoaderFactoryPreservesCpuBackends --gtest_brief=1";
#endif
        EXPECT_EQ(std::system(command.c_str()), 0);
        return;
    }

    ScopedSignerPins trustedSigner(signer().fingerprint);
    PluginLoader loader({signer().fingerprint});
    TemporaryPluginDirectory directory;
    const fs::path pluginPath = directory.copyAndSign(
        THEMIS_ADMISSION_FIXTURE_BOOTSTRAP, "themis_accel_admission_standalone");

    ASSERT_TRUE(loader.loadPlugin(pluginPath.string()));
    auto* backend = dynamic_cast<IVectorBackend*>(
        BackendRegistry::instance().getBackend(BackendType::CPU));
    ASSERT_NE(backend, nullptr);
    EXPECT_EQ(backend->type(), BackendType::CPU);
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

TEST(AccelerationPluginAdmission, CanonicalPathConflictWinsOverHashDeduplication) {
    TemporaryPluginDirectory directory;
    const fs::path providerA = directory.copyAndSign(
        THEMIS_ADMISSION_FIXTURE_IDEMPOTENT, "themis_accel_admission_provider_a");
    const fs::path providerB = directory.copyAndSign(
        THEMIS_ADMISSION_FIXTURE_VALID, "themis_accel_admission_provider_b");
    PluginLoader loader({signer().fingerprint});
    ASSERT_TRUE(loader.loadPlugin(providerA.string()));
    ASSERT_TRUE(loader.loadPlugin(providerB.string()));
#ifdef _WIN32
    GTEST_SKIP() << "Replacing a loaded DLL is not supported on Windows";
#else
    const fs::path replacement = directory.copyAndSign(
        THEMIS_ADMISSION_FIXTURE_IDEMPOTENT, "themis_accel_admission_replacement");
    std::error_code replaceError;
    fs::rename(replacement, providerB, replaceError);
    ASSERT_FALSE(replaceError) << replaceError.message();
    fs::rename(replacement.string() + ".json", providerB.string() + ".json", replaceError);
    ASSERT_FALSE(replaceError) << replaceError.message();

    EXPECT_FALSE(loader.loadPlugin(providerB.string()));
    EXPECT_EQ(loader.getLoadedPlugins().size(), 2u);
#endif
}

TEST(AccelerationPluginAdmission, ReentrantMutationIsRejectedDuringFactoryAndBackendCallbacks) {
    ScopedSignerPins trustedSigner(signer().fingerprint);
    for (const char* point : {
             "factory", "backend-creation", "backend-availability", "backend-name"}) {
        TemporaryPluginDirectory directory;
        const fs::path pluginPath = directory.copyAndSign(
            THEMIS_ADMISSION_FIXTURE_REENTRANT,
            std::string("themis_accel_admission_reentrant_") + point);
        FixtureControlLibrary fixture(pluginPath);
        reentryDirectory = directory.path().string();
        reentryPluginPath = pluginPath.string();
        reentryScanCount.store(99, std::memory_order_release);
        reentryLoadResult.store(true, std::memory_order_release);
        reentryReadCompleted.store(false, std::memory_order_release);
        ReentryMarkerBackend::availabilityCalls_.store(0, std::memory_order_relaxed);
        fixture.setReentryCallback(&ExerciseRegistryMutationReentry);

        {
            ScopedReentryPoint configured(point);
            EXPECT_TRUE(BackendRegistry::instance().loadPlugin(pluginPath.string()));
        }

        EXPECT_TRUE(fixture.reentryCalled()) << point;
        EXPECT_TRUE(reentryReadCompleted.load(std::memory_order_acquire)) << point;
        EXPECT_EQ(reentryScanCount.load(std::memory_order_acquire), 0u) << point;
        EXPECT_FALSE(reentryLoadResult.load(std::memory_order_acquire)) << point;
        EXPECT_EQ(ReentryMarkerBackend::availabilityCalls_.load(
                      std::memory_order_relaxed), 0u) << point;
        BackendRegistry::instance().shutdownAll();
    }
}

TEST(AccelerationPluginAdmission, RejectedBackendDestructionRemainsInsideCallbackGuard) {
    ScopedSignerPins trustedSigner(signer().fingerprint);
    ReentryMarkerBackend::availabilityCalls_.store(0, std::memory_order_relaxed);
    BackendRegistry::instance().registerBackend(
        std::make_unique<RejectedBackendWithReentrantDestructor>());
    EXPECT_EQ(
        ReentryMarkerBackend::availabilityCalls_.load(
            std::memory_order_relaxed),
        0u);
}

TEST(AccelerationPluginAdmission, ReentrantMutationIsRejectedDuringTeardownCallbacks) {
    ScopedSignerPins trustedSigner(signer().fingerprint);
    for (const char* point : {
             "backend-shutdown", "backend-destructor", "plugin-destructor"}) {
        TemporaryPluginDirectory directory;
        const fs::path pluginPath = directory.copyAndSign(
            THEMIS_ADMISSION_FIXTURE_REENTRANT,
            std::string("themis_accel_admission_teardown_") + point);
        FixtureControlLibrary fixture(pluginPath);
        reentryDirectory = directory.path().string();
        reentryPluginPath = pluginPath.string();
        ASSERT_TRUE(BackendRegistry::instance().loadPlugin(pluginPath.string()));
        reentryScanCount.store(99, std::memory_order_release);
        reentryLoadResult.store(true, std::memory_order_release);
        reentryReadCompleted.store(false, std::memory_order_release);
        ReentryMarkerBackend::availabilityCalls_.store(0, std::memory_order_relaxed);
        {
            ScopedReentryPoint configured(point);
            fixture.setReentryCallback(&ExerciseRegistryMutationReentry);
            BackendRegistry::instance().shutdownAll();
        }
        EXPECT_TRUE(fixture.reentryCalled()) << point;
        EXPECT_TRUE(reentryReadCompleted.load(std::memory_order_acquire)) << point;
        EXPECT_EQ(reentryScanCount.load(std::memory_order_acquire), 0u) << point;
        EXPECT_FALSE(reentryLoadResult.load(std::memory_order_acquire)) << point;
        EXPECT_EQ(ReentryMarkerBackend::availabilityCalls_.load(
                      std::memory_order_relaxed), 0u) << point;
    }
}

TEST(AccelerationPluginAdmission, CallbackExceptionsRollbackNewAdmission) {
    ScopedSignerPins trustedSigner(signer().fingerprint);
    TemporaryPluginDirectory directory;
    const fs::path factoryThrow = directory.copyAndSign(
        THEMIS_ADMISSION_FIXTURE_FACTORY_THROW, "themis_accel_admission_factory_throw");
    const fs::path createThrow = directory.copyAndSign(
        THEMIS_ADMISSION_FIXTURE_CREATE_THROW, "themis_accel_admission_create_throw");
    FixtureControlLibrary factoryFixture(factoryThrow);
    FixtureControlLibrary createFixture(createThrow);

    EXPECT_FALSE(BackendRegistry::instance().loadPlugin(factoryThrow.string()));
    EXPECT_FALSE(BackendRegistry::instance().loadPlugin(factoryThrow.string()));
    EXPECT_EQ(factoryFixture.factoryCalls(), 2u);

    EXPECT_FALSE(BackendRegistry::instance().loadPlugin(createThrow.string()));
    EXPECT_FALSE(BackendRegistry::instance().loadPlugin(createThrow.string()));
    EXPECT_EQ(createFixture.factoryCalls(), 2u);
    EXPECT_EQ(createFixture.backendCreations(), 2u);
}

TEST(AccelerationPluginAdmission, DirectoryScanContinuesAfterAdmissionRollback) {
    ScopedSignerPins trustedSigner(signer().fingerprint);
    TemporaryPluginDirectory directory;
    directory.copyAndSign(
        THEMIS_ADMISSION_FIXTURE_VALID, "themis_accel_admission_valid");
    directory.copyAndSign(
        THEMIS_ADMISSION_FIXTURE_CREATE_THROW, "themis_accel_admission_create_throw");

    EXPECT_EQ(BackendRegistry::instance().loadPlugins(directory.path().string()), 1u);
    EXPECT_EQ(BackendRegistry::instance().loadPlugins(directory.path().string()), 0u);
}

TEST(AccelerationPluginAdmission, LoaderRejectsMutationFromPluginDestructor) {
    TemporaryPluginDirectory directory;
    const fs::path pluginPath = directory.copyAndSign(
        THEMIS_ADMISSION_FIXTURE_REENTRANT,
        "themis_accel_admission_loader_reentry");
    FixtureControlLibrary fixture(pluginPath);
    PluginLoader loader({signer().fingerprint});
    ASSERT_TRUE(loader.loadPlugin(pluginPath.string()));

    loaderReentryTarget = &loader;
    loaderReentryPath = pluginPath.string();
    loaderReentryResult.store(true, std::memory_order_release);
    fixture.setReentryCallback(&ExerciseLoaderMutationReentry);
    {
        ScopedReentryPoint configured("plugin-destructor");
        loader.unloadPlugin("AdmissionReentrantFixture");
    }
    loaderReentryTarget = nullptr;

    EXPECT_TRUE(fixture.reentryCalled());
    EXPECT_FALSE(loaderReentryResult.load(std::memory_order_acquire));
    EXPECT_TRUE(loader.getLoadedPlugins().empty());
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
    ScopedSignerPins trustedSigner(signer().fingerprint);
    auto& registry = BackendRegistry::instance();
    std::atomic<bool> observedNull{false};
    registry.registerBackend(std::make_unique<RegistryReentrantDestructorBackend>(observedNull));
    registry.shutdownAll();
    EXPECT_TRUE(observedNull.load(std::memory_order_acquire))
        << "Backend destructors must observe the cleared registry without deadlocking";
    EXPECT_EQ(registry.getBestVectorBackend(), nullptr);
}

TEST(AccelerationPluginAdmission, FailedBackendDestructionKeepsCallbackGuardActive) {
    ScopedSignerPins trustedSigner(signer().fingerprint);
    class ReentrantFailedBackend final : public IVectorBackend {
    public:
        ~ReentrantFailedBackend() override {
            BackendRegistry::instance().registerBackend(
                std::make_unique<ReentryMarkerBackend>());
        }
        const char* name() const noexcept override { return "ReentrantFailedBackend"; }
        BackendType type() const noexcept override { return BackendType::CPU; }
        bool isAvailable() const noexcept override { return false; }
        bool initialize() override { return true; }
        void shutdown() override {}
        BackendCapabilities getCapabilities() const override { return {}; }
        std::vector<float> computeDistances(
            const float*, size_t, size_t, const float*, size_t, bool) override {
            return {};
        }
        std::vector<std::vector<std::pair<uint32_t, float>>> batchKnnSearch(
            const float*, size_t, size_t, const float*, size_t, size_t, bool) override {
            return {};
        }
    };

    ReentryMarkerBackend::availabilityCalls_.store(0, std::memory_order_relaxed);
    BackendRegistry::instance().registerBackend(
        std::make_unique<ReentrantFailedBackend>());
    EXPECT_EQ(ReentryMarkerBackend::availabilityCalls_.load(
                  std::memory_order_relaxed), 0u);
}

TEST(AccelerationPluginAdmission, ConcurrentLoadsWaitForPluginDestructionAndLibraryClosure) {
    for (const bool unloadAll : {false, true}) {
        ScopedSignerPins trustedSigner(signer().fingerprint);
        TemporaryPluginDirectory directory;
        const fs::path pluginPath = directory.copyAndSign(
            THEMIS_ADMISSION_FIXTURE_VALID,
            unloadAll ? "themis_accel_admission_unload_all"
                      : "themis_accel_admission_unload_one");
        PluginLoader loader({signer().fingerprint});
        ASSERT_TRUE(loader.loadPlugin(pluginPath.string()));
        FixtureControlLibrary fixture(pluginPath);

        const fs::path enteredPath = directory.path() / "destructor-entered";
        const fs::path releasePath = directory.path() / "destructor-release";
        ScopedFactoryPause pausePluginDestruction(enteredPath, releasePath);
        std::thread unloader([&] {
            if (unloadAll) {
                loader.unloadAllPlugins();
            } else {
                loader.unloadPlugin("AdmissionValidFollowupFixture");
            }
        });

        const auto destructorDeadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!fs::exists(enteredPath) &&
               std::chrono::steady_clock::now() < destructorDeadline) {
            std::this_thread::yield();
        }
        const bool destructorPaused = fs::exists(enteredPath);

        std::atomic<bool> loadStarted{false};
        std::atomic<bool> loadFinished{false};
        std::atomic<bool> loadResult{false};
        std::thread loaderThread([&] {
            loadStarted.store(true, std::memory_order_release);
            loadResult.store(loader.loadPlugin(pluginPath.string()),
                             std::memory_order_release);
            loadFinished.store(true, std::memory_order_release);
        });

        const auto loadDeadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!loadStarted.load(std::memory_order_acquire) ||
               (!loadFinished.load(std::memory_order_acquire) &&
                fixture.factoryCalls() == 1u &&
                std::chrono::steady_clock::now() < loadDeadline)) {
            std::this_thread::yield();
        }
        const bool factoryEnteredDuringDestruction = fixture.factoryCalls() > 1u;

        {
            std::ofstream release(releasePath);
            release << "release";
        }
        unloader.join();
        loaderThread.join();

        EXPECT_TRUE(destructorPaused);
        EXPECT_FALSE(factoryEnteredDuringDestruction);
        EXPECT_TRUE(loadFinished.load(std::memory_order_acquire));
        EXPECT_TRUE(loadResult.load(std::memory_order_acquire));
        EXPECT_EQ(fixture.factoryCalls(), 2u);
    }
}
