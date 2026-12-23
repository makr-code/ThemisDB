/**
 * @file backend_registry.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


/*
 * Acceleration module — Backend Registry (Central Dispatch Coordinator)
 * ======================================================================
 * BackendRegistry is the process-wide singleton that wires together all
 * acceleration backends.  It is the only component that knows about every
 * available backend and selects the best one per operation category at
 * startup.
 *
 * Dispatch chain position
 * -----------------------
 *   Callers (AQL executor, vector index, geo module)
 *       └─► BackendRegistry::getSelected{Vector,Graph,Geo}Backend()
 *               └─► concrete backend (CUDA / HIP / Vulkan / OpenCL / CPU)
 *                       └─► ANNKernelFallbackDispatcher / GeoKernelFallbackDispatcher
 *                               └─► retry + CPU fallback
 *
 * Key interfaces implemented / exposed
 * -------------------------------------
 *   initializeRuntime(vectorReqs, graphReqs, geoReqs)  — call once at startup
 *   getSelectedVectorBackend()                          — returns best IVectorBackend*
 *   getSelectedGraphBackend()                           — returns best IGraphBackend*
 *   getSelectedGeoBackend()                             — returns best IGeoBackend*
 *   registerBackend(backend)                            — register additional backends
 *   defaultVector/Graph/GeoRequirements()               — factory helpers for CapabilityRequirements
 *
 * Related files
 * -------------
 *   include/acceleration/compute_backend.h     — IComputeBackend interface + RegisteredBackend
 *   src/acceleration/device_manager.cpp        — device enumeration called during autoDetect()
 *   src/acceleration/plugin_loader.cpp         — plugin loading extends the registry
 *   include/acceleration/kernel_fallback_dispatcher.h — downstream retry/fallback dispatchers
 *   src/acceleration/ARCHITECTURE.md           — component diagram and startup flow
 */
#include "acceleration/compute_backend.h"
#include "acceleration/cpu_backend.h"
#include "acceleration/device_manager.h"
#include "acceleration/multi_gpu_backend.h"
#include "acceleration/plugin_loader.h"
#include "utils/logger.h"
#ifdef THEMIS_ENABLE_VULKAN
#include "acceleration/graphics_backends.h"
#endif
#if defined(THEMIS_ENABLE_OPENGL) && !defined(THEMIS_ENABLE_VULKAN)
// graphics_backends.h declares both VulkanVectorBackend and OpenGLVectorBackend.
// Include it here when Vulkan is disabled so OpenGLVectorBackend is reachable.
#include "acceleration/graphics_backends.h"
#endif
#ifdef THEMIS_ENABLE_HIP
#include "acceleration/hip_backend.h"
#endif
#ifdef THEMIS_ENABLE_CUDA
#include "acceleration/cuda_backend.h"
#endif
#ifdef THEMIS_ENABLE_OPENCL
#include "acceleration/opencl_backend.h"
#endif
#include <algorithm>
#include <exception>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>

namespace themis {
namespace acceleration {

// The canonical fallback chain: highest priority first, CPU always last.
// All getBestXBackend() methods traverse this list in order.
static const std::vector<BackendType> kFallbackOrder = {
    BackendType::MULTI_GPU, BackendType::CUDA,   BackendType::HIP,    BackendType::ZLUDA, BackendType::VULKAN,
    BackendType::DIRECTX,   BackendType::ROCM,   BackendType::ONEAPI, BackendType::METAL, BackendType::OPENCL,
    BackendType::OPENGL,    BackendType::WEBGPU, BackendType::CPU,
};

static bool hasAcceleratorDevice(const std::vector<DeviceCapabilityInfo> &devices) noexcept {
    return std::any_of(devices.begin(), devices.end(), [](const DeviceCapabilityInfo &device) {
        return device.is_healthy && device.backend_type != BackendType::CPU;
    });
}

// Singleton instance
BackendRegistry::BackendRegistry() : pluginLoader_(std::make_unique<PluginLoader>()) {
    // Always register CPU backends (fallback)
    registerBackendInternal(std::make_unique<CPUVectorBackend>());
    registerBackendInternal(std::make_unique<CPUGraphBackend>());
    registerBackendInternal(std::make_unique<CPUGeoBackend>());
    registerBackendInternal(std::make_unique<CPUMatrixBackend>());

    // Register CUDA matrix backend for Tensor Core FP16/BF16 acceleration.
    // registerBackend() checks isAvailable() at runtime; silently skipped
    // when no CUDA-capable GPU is detected.
#ifdef THEMIS_ENABLE_CUDA
    registerBackendInternal(std::make_unique<CUDAMatrixBackend>());
#endif

    // Register Vulkan backend when compiled with Vulkan support.
    // registerBackend() checks isAvailable() at runtime, so if no Vulkan
    // ICD is present the backend is silently skipped and CPU remains the
    // fallback. This is the primary fallback path for non-NVIDIA hardware
    // (AMD, Intel, ARM, Qualcomm) that has no CUDA but supports Vulkan 1.x.
#ifdef THEMIS_ENABLE_VULKAN
    registerBackendInternal(std::make_unique<VulkanVectorBackend>());
#endif

    // Register HIP vector and geo backends for AMD GPUs.
    // registerBackend() checks isAvailable() at runtime; both are silently
    // skipped when no ROCm-capable GPU is present.
#ifdef THEMIS_ENABLE_HIP
    registerBackendInternal(std::make_unique<HIPVectorBackend>());
    registerBackendInternal(std::make_unique<HIPGeoBackend>());
#endif

    // Register OpenCL backend for broad hardware compatibility.
    // Supports any OpenCL 1.2+ capable device: NVIDIA, AMD, Intel, ARM, Qualcomm.
    // registerBackend() checks isAvailable() at runtime; silently skipped when
    // no OpenCL ICD is present.
#ifdef THEMIS_ENABLE_OPENCL
    registerBackendInternal(std::make_unique<OpenCLVectorBackend>());
#endif

    // Register OpenGL Compute Shader backend for platform-wide GPU acceleration.
    // Uses EGL headless context (no display required); falls back to CPU kernels
    // when EGL/GL 4.3+ is unavailable so initialize() always succeeds.
    // registerBackend() checks isAvailable() at runtime; on systems without a
    // compatible EGL driver the backend still initialises in CPU-fallback mode.
#ifdef THEMIS_ENABLE_OPENGL
    registerBackendInternal(std::make_unique<OpenGLVectorBackend>());
#endif
}

BackendRegistry::~BackendRegistry() {
    shutdownAll();
}

BackendRegistry &BackendRegistry::instance() {
    static BackendRegistry instance;
    return instance;
}

thread_local size_t BackendRegistry::callbackDepth_ = 0;

BackendRegistry::CallbackGuard::CallbackGuard() {
    ++callbackDepth_;
}

BackendRegistry::CallbackGuard::~CallbackGuard() {
    --callbackDepth_;
}

/**
 * @brief Register Backend.
 * @param[in] backend Input parameter.
 * @details Calls: isAvailable(), lock(), THEMIS_INFO(), name(), type(), get(), push_back(), std::move().
 */
void BackendRegistry::registerBackend(std::unique_ptr<IComputeBackend> backend) {
    if (callbackDepth_ != 0) {
        THEMIS_WARN("Rejected reentrant registry backend registration during plugin/backend callback");
        return;
    }
    registerBackendInternal(std::move(backend));
}

void BackendRegistry::registerBackendInternal(std::unique_ptr<IComputeBackend> backend) {
    if (!backend) {
        return;
    }

    CallbackGuard callbackGuard;
    auto pendingBackend = std::move(backend);
    try {
        if (!pendingBackend->isAvailable()) {
            return;
        }
        const std::string backendName = pendingBackend->name();
        const BackendType backendType = pendingBackend->type();
        RegisteredBackend registration;
        registration.base = pendingBackend.get();
        registration.vectorPtr = dynamic_cast<IVectorBackend *>(pendingBackend.get());
        registration.graphPtr = dynamic_cast<IGraphBackend *>(pendingBackend.get());
        registration.geoPtr = dynamic_cast<IGeoBackend *>(pendingBackend.get());
        registration.matrixPtr = dynamic_cast<IMatrixBackend *>(pendingBackend.get());

        std::unique_lock<std::shared_mutex> lock(registryMutex_);
        THEMIS_INFO("Registered backend: {} (type={})", backendName, static_cast<int>(backendType));
        RegisteredBackend &registered = typeIndex_[backendType];
        if (!registered.base) registered.base = registration.base;
        if (!registered.vectorPtr) registered.vectorPtr = registration.vectorPtr;
        if (!registered.graphPtr) registered.graphPtr = registration.graphPtr;
        if (!registered.geoPtr) registered.geoPtr = registration.geoPtr;
        if (!registered.matrixPtr) registered.matrixPtr = registration.matrixPtr;
        backends_.push_back(std::move(pendingBackend));
    } catch (const std::exception &ex) {
        THEMIS_ERROR("Backend registration callback threw: {}", ex.what());
    } catch (...) {
        THEMIS_ERROR("Backend registration callback threw an unknown exception");
    }
}

/**
 * @brief Load Plugins.
 * @param[in] pluginDirectory Input parameter.
 * @return Return value.
 * @details Calls: THEMIS_INFO(), loadPluginsFromDirectory(), getLoadedPlugins(), createVectorBackend(), registerBackend(), std::move(), createGraphBackend(), createGeoBackend().
 */
size_t BackendRegistry::loadPlugins(const std::string &pluginDirectory) {
    if (callbackDepth_ != 0) {
        return 0;
    }
    std::lock_guard<std::recursive_mutex> admissionLock(pluginAdmissionMutex_);
    THEMIS_INFO("Loading acceleration plugins from: {}", pluginDirectory);

    size_t count = pluginLoader_->loadPluginsFromDirectory(pluginDirectory);
    const auto rolledBack = admitPluginBackends(pluginLoader_->getLoadedPlugins());
    count -= std::min(count, rolledBack.size());

    return count;
}

/**
 * @brief Load Plugin.
 * @param[in] pluginPath Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: THEMIS_INFO(), getLoadedPlugins(), empty(), back(), THEMIS_ERROR(), createVectorBackend(), registerBackend(), std::move().
 */
bool BackendRegistry::loadPlugin(const std::string &pluginPath) {
    if (callbackDepth_ != 0) {
        return false;
    }
    std::lock_guard<std::recursive_mutex> admissionLock(pluginAdmissionMutex_);
    THEMIS_INFO("Loading acceleration plugin: {}", pluginPath);

    const size_t previousPluginCount = pluginLoader_->getLoadedPluginNames().size();
    if (!pluginLoader_->loadPlugin(pluginPath)) {
        return false;
    }

    const auto plugins = pluginLoader_->getLoadedPlugins();
    const auto pluginNames = pluginLoader_->getLoadedPluginNames();
    std::string newlyLoadedName;
    if (plugins.size() > previousPluginCount) {
        newlyLoadedName = pluginNames.back();
    }
    const auto rolledBack = admitPluginBackends(plugins);
    return newlyLoadedName.empty() ||
           std::find(rolledBack.begin(), rolledBack.end(), newlyLoadedName) == rolledBack.end();
}

std::vector<std::string>
BackendRegistry::admitPluginBackends(const std::vector<BackendPlugin *> &plugins) {
    struct PendingBackend {
        std::unique_ptr<IComputeBackend> backend;
        std::string name;
        BackendType type;
        RegisteredBackend registration;
    };
    struct PendingPlugin {
        std::string name;
        std::vector<PendingBackend> backends;
    };

    std::unordered_set<std::string> alreadyRegistered;
    {
        std::shared_lock<std::shared_mutex> lock(registryMutex_);
        alreadyRegistered = registeredPluginNames_;
    }

    std::vector<std::string> rolledBackNames;
    {
        CallbackGuard callbackGuard;
        std::vector<PendingPlugin> pendingPlugins;
        const auto pluginNames = pluginLoader_->getLoadedPluginNames();
        for (size_t index = 0; index < plugins.size(); ++index) {
            BackendPlugin *plugin = plugins[index];
            if (!plugin) {
                continue;
            }
            const std::string storedName =
                index < pluginNames.size() ? pluginNames[index] : std::string();
            try {
                const char *pluginName = plugin->pluginName();
                if (!pluginName || pluginName[0] == '\0') {
                    continue;
                }
                PendingPlugin pending;
                pending.name = pluginName;
                if (alreadyRegistered.find(pending.name) != alreadyRegistered.end()) {
                    continue;
                }

                auto prepare = [&pending](std::unique_ptr<IComputeBackend> backend) {
                    if (!backend || !backend->isAvailable()) {
                        return;
                    }
                    PendingBackend result;
                    result.name = backend->name();
                    result.type = backend->type();
                    result.registration.base = backend.get();
                    result.registration.vectorPtr = dynamic_cast<IVectorBackend *>(backend.get());
                    result.registration.graphPtr = dynamic_cast<IGraphBackend *>(backend.get());
                    result.registration.geoPtr = dynamic_cast<IGeoBackend *>(backend.get());
                    result.registration.matrixPtr = dynamic_cast<IMatrixBackend *>(backend.get());
                    result.backend = std::move(backend);
                    pending.backends.push_back(std::move(result));
                };

                prepare(plugin->createVectorBackend());
                prepare(plugin->createGraphBackend());
                prepare(plugin->createGeoBackend());
                pendingPlugins.push_back(std::move(pending));
                alreadyRegistered.insert(pending.name);
            } catch (const std::exception &ex) {
                if (!storedName.empty()) {
                    rolledBackNames.push_back(storedName);
                }
                THEMIS_ERROR("Plugin backend admission callback threw: {}", ex.what());
            } catch (...) {
                if (!storedName.empty()) {
                    rolledBackNames.push_back(storedName);
                }
                THEMIS_ERROR("Plugin backend admission callback threw an unknown exception");
            }
        }

        // All plugin entry points and backend virtual methods above run without
        // registryMutex_. Publish the entire admission batch in one write section
        // so selectors see either the old registry or the complete new batch.
        std::vector<PendingBackend> rejectedBackends;
        std::unique_lock<std::shared_mutex> lock(registryMutex_);
        for (auto &plugin : pendingPlugins) {
            if (!registeredPluginNames_.insert(plugin.name).second) {
                for (auto &backend : plugin.backends) {
                    rejectedBackends.push_back(std::move(backend));
                }
                continue;
            }
            for (auto &backend : plugin.backends) {
                THEMIS_INFO("Registered backend: {} (type={})", backend.name,
                            static_cast<int>(backend.type));
                RegisteredBackend &registered = typeIndex_[backend.type];
                if (!registered.base) registered.base = backend.registration.base;
                if (!registered.vectorPtr) registered.vectorPtr = backend.registration.vectorPtr;
                if (!registered.graphPtr) registered.graphPtr = backend.registration.graphPtr;
                if (!registered.geoPtr) registered.geoPtr = backend.registration.geoPtr;
                if (!registered.matrixPtr) registered.matrixPtr = backend.registration.matrixPtr;
                backends_.push_back(std::move(backend.backend));
            }
        }
        lock.unlock();
    }

    for (const auto &name : rolledBackNames) {
        pluginLoader_->unloadPlugin(name);
    }
    return rolledBackNames;
}

IComputeBackend *BackendRegistry::getBackend(BackendType type) const {
    /**
     * @brief Lock.
     * @param[in] registryMutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock<std::shared_mutex> lock(registryMutex_);
    auto it = typeIndex_.find(type);
    return (it != typeIndex_.end()) ? it->second.base : nullptr;
}

// static
const std::vector<BackendType> &BackendRegistry::getFallbackOrder() noexcept {
    return kFallbackOrder;
}

// Internal helper: extract the typed interface pointer for template type T from
// a RegisteredBackend entry.  Specialisations cover all four typed interfaces
// plus the base IComputeBackend (for selectBackendFor).  The primary template
// returns nullptr so that an unknown T compiles but produces no result.
template <typename T> static T *getTypedPtr(const RegisteredBackend &) noexcept = delete;
template <> [[maybe_unused]] IComputeBackend *getTypedPtr<IComputeBackend>(const RegisteredBackend &rb) noexcept {
    return rb.base;
}
template <> IVectorBackend *getTypedPtr<IVectorBackend>(const RegisteredBackend &rb) noexcept {
    return rb.vectorPtr;
}
template <> IGraphBackend *getTypedPtr<IGraphBackend>(const RegisteredBackend &rb) noexcept {
    return rb.graphPtr;
}
template <> IGeoBackend *getTypedPtr<IGeoBackend>(const RegisteredBackend &rb) noexcept {
    return rb.geoPtr;
}
template <> IMatrixBackend *getTypedPtr<IMatrixBackend>(const RegisteredBackend &rb) noexcept {
    return rb.matrixPtr;
}

// Internal helper: traverse kFallbackOrder and return the first backend that
// satisfies reqs and exposes the typed interface T.  Uses the pre-built
// typeIndex for O(|kFallbackOrder|) lookup; each priority level costs a
// single hash-map lookup rather than an O(|backends|) linear scan.
//
// T must be one of IVectorBackend, IGraphBackend, IGeoBackend, or IMatrixBackend.
//
// NOTE: callers must hold at least a shared lock on BackendRegistry::registryMutex_
// before calling this function.  The lock is NOT acquired here to allow both
// shared (read-only) and exclusive (write) callers to reuse the same helper.
template <typename T>
static T *selectTyped(const std::unordered_map<BackendType, RegisteredBackend> &index,
                      const BackendRegistry::CapabilityRequirements &reqs,
                      bool cpuOnlyEnvironment = false) noexcept {
    for (auto type : kFallbackOrder) {
        if (cpuOnlyEnvironment && type != BackendType::CPU) {
            continue;
        }
        auto it = index.find(type);
        if (it == index.end()) {
            continue;
        }
        T *typed = getTypedPtr<T>(it->second);
        if (!typed) {
            continue;
        }
        if (!BackendRegistry::satisfies(typed->getCapabilities(), reqs)) {
            continue;
        }
        return typed;
    }
    return nullptr;
}

IComputeBackend *BackendRegistry::selectBackendFor(const CapabilityRequirements &reqs) const {
    /**
     * @brief Lock.
     * @param[in] registryMutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock<std::shared_mutex> lock(registryMutex_);
    const bool cpuOnlyEnvironment = runtimeInitialized_.load(std::memory_order_acquire)
                                 && !hasAcceleratorDevice(cachedDeviceInfo_);
    // Uses the full backends_ list so that all registered IComputeBackend
    // instances (including specialised backends that share a BackendType) are
    // considered.  No dynamic_cast is needed — all backends are IComputeBackend.
    for (auto type : kFallbackOrder) {
        if (cpuOnlyEnvironment && type != BackendType::CPU) {
            continue;
        }
        for (const auto &backend : backends_) {
            if (backend->type() == type && satisfies(backend->getCapabilities(), reqs)) {
                return backend.get();
            }
        }
    }
    return nullptr;
}

IVectorBackend *BackendRegistry::selectVectorBackendFor(const CapabilityRequirements &reqs) const {
    /**
     * @brief Lock.
     * @param[in] registryMutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock<std::shared_mutex> lock(registryMutex_);
    const bool cpuOnlyEnvironment = runtimeInitialized_.load(std::memory_order_acquire)
                                 && !hasAcceleratorDevice(cachedDeviceInfo_);
    return selectTyped<IVectorBackend>(typeIndex_, reqs, cpuOnlyEnvironment);
}

IGraphBackend *BackendRegistry::selectGraphBackendFor(const CapabilityRequirements &reqs) const {
    /**
     * @brief Lock.
     * @param[in] registryMutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock<std::shared_mutex> lock(registryMutex_);
    const bool cpuOnlyEnvironment = runtimeInitialized_.load(std::memory_order_acquire)
                                 && !hasAcceleratorDevice(cachedDeviceInfo_);
    return selectTyped<IGraphBackend>(typeIndex_, reqs, cpuOnlyEnvironment);
}

IGeoBackend *BackendRegistry::selectGeoBackendFor(const CapabilityRequirements &reqs) const {
    /**
     * @brief Lock.
     * @param[in] registryMutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock<std::shared_mutex> lock(registryMutex_);
    const bool cpuOnlyEnvironment = runtimeInitialized_.load(std::memory_order_acquire)
                                 && !hasAcceleratorDevice(cachedDeviceInfo_);
    return selectTyped<IGeoBackend>(typeIndex_, reqs, cpuOnlyEnvironment);
}

IMatrixBackend *BackendRegistry::selectMatrixBackendFor(const CapabilityRequirements &reqs) const {
    /**
     * @brief Lock.
     * @param[in] registryMutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock<std::shared_mutex> lock(registryMutex_);
    const bool cpuOnlyEnvironment = runtimeInitialized_.load(std::memory_order_acquire)
                                 && !hasAcceleratorDevice(cachedDeviceInfo_);
    return selectTyped<IMatrixBackend>(typeIndex_, reqs, cpuOnlyEnvironment);
}

IVectorBackend *BackendRegistry::getBestVectorBackend() const {
    /**
     * @brief Lock.
     * @param[in] registryMutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock<std::shared_mutex> lock(registryMutex_);
    const bool cpuOnlyEnvironment = runtimeInitialized_.load(std::memory_order_acquire)
                                 && !hasAcceleratorDevice(cachedDeviceInfo_);
    for (auto type : kFallbackOrder) {
        if (cpuOnlyEnvironment && type != BackendType::CPU) {
            continue;
        }
        auto it = typeIndex_.find(type);
        if (it != typeIndex_.end() && it->second.vectorPtr) {
            return it->second.vectorPtr;
        }
    }
    return nullptr;
}

IGraphBackend *BackendRegistry::getBestGraphBackend() const {
    /**
     * @brief Lock.
     * @param[in] registryMutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock<std::shared_mutex> lock(registryMutex_);
    const bool cpuOnlyEnvironment = runtimeInitialized_.load(std::memory_order_acquire)
                                 && !hasAcceleratorDevice(cachedDeviceInfo_);
    for (auto type : kFallbackOrder) {
        if (cpuOnlyEnvironment && type != BackendType::CPU) {
            continue;
        }
        auto it = typeIndex_.find(type);
        if (it != typeIndex_.end() && it->second.graphPtr) {
            return it->second.graphPtr;
        }
    }
    return nullptr;
}

IGeoBackend *BackendRegistry::getBestGeoBackend() const {
    /**
     * @brief Lock.
     * @param[in] registryMutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock<std::shared_mutex> lock(registryMutex_);
    const bool cpuOnlyEnvironment = runtimeInitialized_.load(std::memory_order_acquire)
                                 && !hasAcceleratorDevice(cachedDeviceInfo_);
    for (auto type : kFallbackOrder) {
        if (cpuOnlyEnvironment && type != BackendType::CPU) {
            continue;
        }
        auto it = typeIndex_.find(type);
        if (it != typeIndex_.end() && it->second.geoPtr) {
            return it->second.geoPtr;
        }
    }
    return nullptr;
}

IMatrixBackend *BackendRegistry::getBestMatrixBackend() const {
    /**
     * @brief Lock.
     * @param[in] registryMutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock<std::shared_mutex> lock(registryMutex_);
    const bool cpuOnlyEnvironment = runtimeInitialized_.load(std::memory_order_acquire)
                                 && !hasAcceleratorDevice(cachedDeviceInfo_);
    for (auto type : kFallbackOrder) {
        if (cpuOnlyEnvironment && type != BackendType::CPU) {
            continue;
        }
        auto it = typeIndex_.find(type);
        if (it != typeIndex_.end() && it->second.matrixPtr) {
            return it->second.matrixPtr;
        }
    }
    return nullptr;
}

/**
 * @brief Auto Detect.
 * @details Calls: THEMIS_INFO(), MultiGPUVectorBackend::detectGPUCount(), registerBackend(), loadPlugins(), lock(), size(), getCapabilities(), THEMIS_DEBUG().
 */
void BackendRegistry::autoDetect() {
    if (callbackDepth_ != 0) {
        return;
    }
    THEMIS_INFO("Auto-detecting acceleration backends...");

    // Register multi-GPU sharding backend when multiple GPUs are visible.
    // This is done before plugin loading so it appears at the head of the
    // fallback chain and getBestVectorBackend() returns it first.
    // registerBackend() acquires the exclusive lock internally — no outer lock here.
    if (MultiGPUVectorBackend::detectGPUCount() >= 2) {
        registerBackend(std::make_unique<MultiGPUVectorBackend>());
    }

    // Try to load plugins from standard locations
    std::vector<std::string> pluginPaths = {
        "./plugins",                     // Current directory
        "./lib/themis/plugins",          // Relative to binary
        "/usr/local/lib/themis/plugins", // System-wide (Linux)
        "/opt/themis/plugins",           // Alternative system location
#ifdef _WIN32
        "C:/Program Files/ThemisDB/plugins",
#endif
    };

    for (const auto &path : pluginPaths) {
        loadPlugins(path);
    }

    // Acquire shared lock only for the read-only logging pass.
    std::shared_lock<std::shared_mutex> lock(registryMutex_);
    THEMIS_INFO("Total backends available: {}",backends_.size());

    // Print available backends
    for (const auto &backend : backends_) {
        auto caps = backend->getCapabilities();
        THEMIS_DEBUG("  - {} (Vector:{} Graph:{} Geo:{})", backend->name(), (caps.supportsVectorOps ? "Yes" : "No"),
                     (caps.supportsGraphOps ? "Yes" : "No"), (caps.supportsGeoOps ? "Yes" : "No"));
    }
}

std::vector<BackendType> BackendRegistry::getAvailableBackends() const {
    /**
     * @brief Lock.
     * @param[in] registryMutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock<std::shared_mutex> lock(registryMutex_);
    std::vector<BackendType> types = {};

    types.reserve(backends_.size());

    for (const auto &backend : backends_) {
        types.push_back(backend->type());
    }

    return types;
}

/**
 * @brief Shutdown All.
 * @details Calls: THEMIS_INFO(), lock(), shutdown(), clear(), store(), unlock(), unloadAllPlugins().
 */
void BackendRegistry::shutdownAll() {
    if (callbackDepth_ != 0) {
        return;
    }
    THEMIS_INFO("Shutting down all acceleration backends...");

    std::unique_lock<std::recursive_mutex> admissionLock(pluginAdmissionMutex_);
    std::unique_lock<std::mutex> pluginLoaderOperationLock;
    if (pluginLoader_) {
        pluginLoaderOperationLock =
            std::unique_lock<std::mutex>(pluginLoader_->operationMutex_);
    }
    std::vector<std::unique_ptr<IComputeBackend>> detachedBackends;
    {
        std::unique_lock<std::shared_mutex> lock(registryMutex_);
        detachedBackends.swap(backends_);
        typeIndex_.clear();
        registeredPluginNames_.clear();

        // Clear cached startup selections while the objects are still alive.
        selectedVectorBackend_ = nullptr;
        selectedGraphBackend_  = nullptr;
        selectedGeoBackend_    = nullptr;
        runtimeInitialized_.store(false, std::memory_order_release);
        cachedDeviceInfo_.clear();
    }

    // Detach plugin handles without invoking plugin code. Keep their libraries
    // mapped until all backend shutdown/destruction callbacks have completed.
    std::vector<PluginLoader::PluginHandle> detachedPlugins;
    if (pluginLoader_) {
        detachedPlugins = pluginLoader_->detachAllPlugins();
    }

    {
        CallbackGuard callbackGuard;
        for (auto &backend : detachedBackends) {
            try {
                backend->shutdown();
            } catch (const std::exception &ex) {
                THEMIS_ERROR("Backend shutdown threw during registry teardown: {}", ex.what());
            } catch (...) {
                THEMIS_ERROR("Backend shutdown threw an unknown exception during registry teardown");
            }
        }
        detachedBackends.clear();
        if (pluginLoader_) {
            pluginLoader_->destroyPluginHandles(std::move(detachedPlugins));
        }
    }
}

// ---------------------------------------------------------------------------
// Default capability requirements
// ---------------------------------------------------------------------------

// static
BackendRegistry::CapabilityRequirements BackendRegistry::defaultVectorRequirements() noexcept {
    CapabilityRequirements reqs;
    reqs.needsVectorOps     = true;
    reqs.requiredPrecisions = PrecisionMode::FP32;
    reqs.requiredMetrics
        = metricBit(DistanceMetric::L2) | metricBit(DistanceMetric::COSINE) | metricBit(DistanceMetric::INNER_PRODUCT);
    return reqs;
}

// static
BackendRegistry::CapabilityRequirements BackendRegistry::defaultGraphRequirements() noexcept {
    CapabilityRequirements reqs;
    reqs.needsGraphOps = true;
    return reqs;
}

// static
BackendRegistry::CapabilityRequirements BackendRegistry::defaultGeoRequirements() noexcept {
    CapabilityRequirements reqs;
    reqs.needsGeoOps        = true;
    reqs.requiredPrecisions = PrecisionMode::FP32;
    return reqs;
}

// ---------------------------------------------------------------------------
// Runtime startup initialization
// ---------------------------------------------------------------------------

/**
 * @brief Initialize Runtime.
 * @param[in] vectorReqs Input parameter.
 * @param[in] graphReqs Input parameter.
 * @param[in] geoReqs Input parameter.
 * @details Calls: THEMIS_INFO(), DeviceManager::instance(), refresh(), logDeviceInfo(), autoDetect(), lock(), std::move(), hasAcceleratorDevice().
 */
void BackendRegistry::initializeRuntime(const CapabilityRequirements &vectorReqs,
                                        const CapabilityRequirements &graphReqs,
                                        const CapabilityRequirements &geoReqs) {
    if (callbackDepth_ != 0) {
        return;
    }
    THEMIS_INFO("Initializing acceleration runtime with capability-driven backend selection...");

    // Hardware probing and plugin loading are done without the registry lock
    // because autoDetect()/loadPlugins() call registerBackend() which acquires
    // the exclusive lock themselves.
    //
    // Step 1: Probe hardware (lock-free — DeviceManager has its own concurrency).
    std::vector<DeviceCapabilityInfo> deviceSnapshot = DeviceManager::instance().refresh();
    DeviceManager::instance().logDeviceInfo();

    // Step 2: Discover and load all available backends (registerBackend locks internally).
    autoDetect();

    // Step 3: Capability-driven selection + write results under exclusive lock.
    {
        std::unique_lock<std::shared_mutex> lock(registryMutex_);
        cachedDeviceInfo_ = std::move(deviceSnapshot);
        const bool cpuOnlyEnvironment = !hasAcceleratorDevice(cachedDeviceInfo_);
        // selectTyped() requires the lock to be held (shared is sufficient; we
        // hold exclusive here so it is already satisfied).
        selectedVectorBackend_ = selectTyped<IVectorBackend>(typeIndex_, vectorReqs, cpuOnlyEnvironment);
        selectedGraphBackend_  = selectTyped<IGraphBackend>(typeIndex_, graphReqs, cpuOnlyEnvironment);
        selectedGeoBackend_    = selectTyped<IGeoBackend>(typeIndex_, geoReqs, cpuOnlyEnvironment);
        runtimeInitialized_.store(true, std::memory_order_release);
    }

    // Log the selected backends so operators can confirm the startup choice.
    // Acquire a shared lock for the read-only log pass.
    std::shared_lock<std::shared_mutex> rlock(registryMutex_);
    auto logSelection = [](const char *category, const IComputeBackend *b) {
        if (b) {
            THEMIS_INFO("[acceleration] Selected {} backend: {} (type={})", category, b->name(),
                        static_cast<int>(b->type()));
        } else {
            THEMIS_WARN("[acceleration] No suitable {} backend found — operation category unavailable.", category);
        }
    };

    logSelection("vector", selectedVectorBackend_);
    logSelection("graph", selectedGraphBackend_);
    logSelection("geo", selectedGeoBackend_);
}

IVectorBackend *BackendRegistry::getSelectedVectorBackend() const noexcept {
    /**
     * @brief Lock.
     * @param[in] registryMutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock<std::shared_mutex> lock(registryMutex_);
    return selectedVectorBackend_;
}

IGraphBackend *BackendRegistry::getSelectedGraphBackend() const noexcept {
    /**
     * @brief Lock.
     * @param[in] registryMutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock<std::shared_mutex> lock(registryMutex_);
    return selectedGraphBackend_;
}

IGeoBackend *BackendRegistry::getSelectedGeoBackend() const noexcept {
    /**
     * @brief Lock.
     * @param[in] registryMutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock<std::shared_mutex> lock(registryMutex_);
    return selectedGeoBackend_;
}

bool BackendRegistry::isRuntimeInitialized() const noexcept {
    return runtimeInitialized_.load(std::memory_order_acquire);
}

std::vector<DeviceCapabilityInfo> BackendRegistry::deviceInfo() const noexcept {
    /**
     * @brief Lock.
     * @param[in] registryMutex_ Input parameter.
     * @return Return value.
     */
    std::shared_lock<std::shared_mutex> lock(registryMutex_);
    return cachedDeviceInfo_;
}

} // namespace acceleration
} // namespace themis
