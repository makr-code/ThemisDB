#include "acceleration/plugin_loader.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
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

class AdmissionFixtureBackend final : public themis::acceleration::IVectorBackend {
public:
    const char* name() const noexcept override { return "AdmissionFixtureBackend"; }
    themis::acceleration::BackendType type() const noexcept override {
        return themis::acceleration::BackendType::OPENCL;
    }
    bool isAvailable() const noexcept override { return true; }
    bool initialize() override { return true; }
    void shutdown() override {}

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
        return std::make_unique<AdmissionFixtureBackend>();
    }
    std::unique_ptr<themis::acceleration::IGraphBackend> createGraphBackend() override {
        return nullptr;
    }
    std::unique_ptr<themis::acceleration::IGeoBackend> createGeoBackend() override {
        return nullptr;
    }
};

} // namespace

extern "C" THEMIS_PLUGIN_EXPORT std::size_t GetAdmissionFixtureFactoryCalls() {
    return factory_calls.load(std::memory_order_acquire);
}

extern "C" THEMIS_PLUGIN_EXPORT std::size_t GetAdmissionFixtureBackendCreations() {
    return backend_creations.load(std::memory_order_acquire);
}

extern "C" THEMIS_PLUGIN_EXPORT themis::acceleration::BackendPlugin* CreateBackendPlugin() {
    factory_calls.fetch_add(1, std::memory_order_acq_rel);
    const char* enteredPath = std::getenv("THEMIS_PLUGIN_ADMISSION_FACTORY_ENTERED");
    const char* releasePath = std::getenv("THEMIS_PLUGIN_ADMISSION_FACTORY_RELEASE");
    if (enteredPath && releasePath) {
        {
            std::ofstream entered(enteredPath);
            entered << "entered";
        }
        while (!std::filesystem::exists(releasePath)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    return new AdmissionFixturePlugin();
}
