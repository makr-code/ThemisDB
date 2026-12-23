#include "acceleration/plugin_loader.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <thread>

#ifndef THEMIS_TEST_PLUGIN_NAME
#define THEMIS_TEST_PLUGIN_NAME "AdmissionFixture"
#endif

#ifndef THEMIS_TEST_PLUGIN_VERSION
#define THEMIS_TEST_PLUGIN_VERSION "1"
#endif

namespace {

std::atomic<std::size_t> factory_calls{0};
std::atomic<std::size_t> backend_creations{0};
std::atomic<bool> reentry_called{false};
using ReentryCallback = void (*)();
ReentryCallback reentry_callback = nullptr;

void runReentryCallback(const char* point) {
    const char* configuredPoint =
        std::getenv("THEMIS_PLUGIN_ADMISSION_REENTRY_POINT");
    if (configuredPoint && point && std::string(configuredPoint) == point) {
        bool expected = false;
        if (reentry_called.compare_exchange_strong(expected, true,
                                                  std::memory_order_acq_rel) &&
            reentry_callback) {
            reentry_callback();
        }
    }
}

void pauseAtConfiguredPoint() {
    const char* enteredPath = std::getenv("THEMIS_PLUGIN_ADMISSION_FACTORY_ENTERED");
    const char* releasePath = std::getenv("THEMIS_PLUGIN_ADMISSION_FACTORY_RELEASE");
    if (!enteredPath || !releasePath) {
        return;
    }
    {
        std::ofstream entered(enteredPath);
        entered << "entered";
    }
    while (!std::filesystem::exists(releasePath)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

class AdmissionFixtureBackend final : public themis::acceleration::IVectorBackend {
public:
    ~AdmissionFixtureBackend() override {
        runReentryCallback("backend-destructor");
    }
    const char* name() const noexcept override {
        runReentryCallback("backend-name");
        return "AdmissionFixtureBackend";
    }
    themis::acceleration::BackendType type() const noexcept override {
        return themis::acceleration::BackendType::OPENCL;
    }
    bool isAvailable() const noexcept override {
        runReentryCallback("backend-availability");
        return true;
    }
    bool initialize() override { return true; }
    void shutdown() override { runReentryCallback("backend-shutdown"); }

    themis::acceleration::BackendCapabilities getCapabilities() const override {
        themis::acceleration::BackendCapabilities capabilities;
        capabilities.supportsVectorOps = true;
        capabilities.supportedPrecisions = themis::acceleration::PrecisionMode::FP32;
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
};

class AdmissionFixturePlugin final : public themis::acceleration::BackendPlugin {
public:
    const char* pluginName() const noexcept override { return THEMIS_TEST_PLUGIN_NAME; }
    const char* pluginVersion() const noexcept override { return THEMIS_TEST_PLUGIN_VERSION; }
    themis::acceleration::BackendType backendType() const noexcept override {
        return themis::acceleration::BackendType::OPENCL;
    }
    std::unique_ptr<themis::acceleration::IVectorBackend> createVectorBackend() override {
        backend_creations.fetch_add(1, std::memory_order_acq_rel);
#ifdef THEMIS_TEST_CREATE_THROWS
        throw std::runtime_error("fixture backend creation failure");
#else
        runReentryCallback("backend-creation");
        return std::make_unique<AdmissionFixtureBackend>();
#endif
    }
    std::unique_ptr<themis::acceleration::IGraphBackend> createGraphBackend() override {
        return nullptr;
    }
    std::unique_ptr<themis::acceleration::IGeoBackend> createGeoBackend() override {
        return nullptr;
    }
    ~AdmissionFixturePlugin() override {
        runReentryCallback("plugin-destructor");
        pauseAtConfiguredPoint();
    }
};

} // namespace

extern "C" THEMIS_PLUGIN_EXPORT std::size_t GetAdmissionFixtureFactoryCalls() {
    return factory_calls.load(std::memory_order_acquire);
}

extern "C" THEMIS_PLUGIN_EXPORT std::size_t GetAdmissionFixtureBackendCreations() {
    return backend_creations.load(std::memory_order_acquire);
}

extern "C" THEMIS_PLUGIN_EXPORT void SetAdmissionFixtureReentryCallback(
    ReentryCallback callback) {
    reentry_callback = callback;
    reentry_called.store(false, std::memory_order_release);
}

extern "C" THEMIS_PLUGIN_EXPORT bool GetAdmissionFixtureReentryCalled() {
    return reentry_called.load(std::memory_order_acquire);
}

extern "C" THEMIS_PLUGIN_EXPORT themis::acceleration::BackendPlugin* CreateBackendPlugin() {
    factory_calls.fetch_add(1, std::memory_order_acq_rel);
#ifdef THEMIS_TEST_FACTORY_THROWS
    throw std::runtime_error("fixture factory failure");
#endif
    runReentryCallback("factory");
    pauseAtConfiguredPoint();
#ifdef THEMIS_TEST_FACTORY_REGISTRY_LOOKUP
    (void)themis::acceleration::BackendRegistry::instance().getBestVectorBackend();
#endif
    return new AdmissionFixturePlugin();
}
