/**
 * @file plugin_loader.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include "acceleration/compute_backend.h"
#include <string>
#include <memory>
#include <functional>
#include <mutex>
#include <vector>

namespace themis {
namespace acceleration {

class BackendPlugin {
public:
    /**
     * @brief Backend Plugin.
     * @return Return value.
     */
    virtual ~BackendPlugin() = default;
    
    /**
     * @brief Plugin Name.
     * @return Pointer to the result.
     * @note Exception safety: noexcept.
     */
    virtual const char* pluginName() const noexcept = 0;
    
    /**
     * @brief Plugin Version.
     * @return Pointer to the result.
     * @note Exception safety: noexcept.
     */
    virtual const char* pluginVersion() const noexcept = 0;
    
    /**
     * @brief Backend Type.
     * @return Return value.
     * @note Exception safety: noexcept.
     */
    virtual BackendType backendType() const noexcept = 0;
    
    /**
     * @brief Create Vector Backend.
     * @return Return value.
     */
    virtual std::unique_ptr<IVectorBackend> createVectorBackend() = 0;
    
    /**
     * @brief Create Graph Backend.
     * @return Return value.
     */
    virtual std::unique_ptr<IGraphBackend> createGraphBackend() = 0;
    
    /**
     * @brief Create Geo Backend.
     * @return Return value.
     */
    virtual std::unique_ptr<IGeoBackend> createGeoBackend() = 0;
};

class PluginLoader {
public:
    /**
     * @brief Construct a loader using configured trusted signer fingerprints.
     * @throws std::invalid_argument if a configured fingerprint is malformed.
     */
    PluginLoader();

    /**
     * @brief Construct a loader with explicit trusted signer fingerprints.
     * @param trusted_signer_fingerprints SHA-256 fingerprints of trusted X.509
     *        signer certificates. An empty set rejects all plugins.
     * @throws std::invalid_argument if a fingerprint is malformed.
     */
    explicit PluginLoader(std::vector<std::string> trusted_signer_fingerprints);
    
    ~PluginLoader();
    
    /**
     * @brief Load Plugin.
     * @param[in] libraryPath Input parameter.
     * @return True when the plugin was admitted or was already admitted
     *         with identical signed content; conflicting definitions and
     *         verification failures return false.
     * @note Thread safety: Concurrent load, scan, and unload operations are
     *        serialized through plugin destruction and library closure.
     *        Returned plugin pointers are borrowed and remain valid only while
     *        the plugin is not unloaded.
     */
    bool loadPlugin(const std::string& libraryPath);
    
    /**
     * @brief Load Plugins From Directory.
     * @param[in] directoryPath Input parameter.
     * @return Number of newly admitted plugins; identical admitted providers
     *         do not contribute to the count.
     * @note Thread safety: Mutating load, scan, and unload operations are
     *        serialized. Reentrant mutation from plugin code is rejected;
     *        read-only snapshots may continue during teardown.
     *        Pointers returned by getLoadedPlugins() remain borrowed and are
     *        not protected after that call returns.
     */
    size_t loadPluginsFromDirectory(const std::string& directoryPath);
    
    /**
     * @brief Unload Plugin.
     * @param[in] pluginName Input parameter.
     * @note Thread safety: Mutating load, scan, and unload operations are serialized
     *        through destruction and library closure. State snapshots remain
     *        available during teardown but do not extend plugin lifetimes.
     */
    void unloadPlugin(const std::string& pluginName);
    
    /**
     * @brief Unload All Plugins.
     * @note Thread safety: The loader operation and mutation guard remain active until
     *        every plugin destructor and library close complete, so another
     *        load/scan cannot overlap teardown. Reentrant mutation is rejected.
     *        Snapshot operations may continue during teardown but do not extend
     *        plugin lifetimes.
     */
    void unloadAllPlugins();
    
    /**
     * @brief Get Plugin.
     * @param[in] pluginName Input parameter.
     * @return Borrowed pointer, or nullptr if not loaded. Its lifetime is not
     *         extended or protected after this call returns.
     */
    BackendPlugin* getPlugin(const std::string& pluginName) const;
    
    /**
     * @brief Get Loaded Plugins.
     * @return Borrowed plugin pointers. Each remains valid only while its
     *         plugin is loaded; this snapshot does not extend plugin lifetime
     *         or synchronize later pointer use with unload operations.
     */
    std::vector<BackendPlugin*> getLoadedPlugins() const;

private:
    struct PluginHandle {
        void* libraryHandle = nullptr;  /// OS-specific handle (HMODULE on Windows, void* on Unix)
        std::unique_ptr<BackendPlugin> plugin;  /// Plugin instance
        std::string name;                       /// Plugin name from metadata
        std::string path;                       /// File path of the loaded library
        std::string fileHash;                   /// SHA-256 hash for security verification
    };
    
    std::vector<PluginHandle> plugins_;
    std::vector<std::string> trusted_signer_fingerprints_;
    mutable std::mutex operationMutex_;
    mutable std::recursive_mutex mutex_;

    class CallbackGuard {
    public:
        CallbackGuard();
        ~CallbackGuard();
        CallbackGuard(const CallbackGuard&) = delete;
        CallbackGuard& operator=(const CallbackGuard&) = delete;
    };
    static thread_local size_t callbackDepth_;

    bool loadPluginLocked(const std::string& libraryPath);
    std::vector<std::string> getLoadedPluginNames() const;
    std::vector<PluginHandle> detachAllPlugins();
    void destroyPluginHandles(std::vector<PluginHandle> plugins);

    friend class BackendRegistry;
    
    /**
     * @brief Load Library.
     * @param[in] path Input parameter.
     * @return Pointer to the result.
     */
    void* loadLibrary(const std::string& path);
    
    /**
     * @brief Get Symbol.
     * @param[in,out] handle Input/output parameter.
     * @param[in] symbolName Input parameter.
     * @return Pointer to the result.
     */
    void* getSymbol(void* handle, const std::string& symbolName);
    
    /**
     * @brief Unload Library.
     * @param[in,out] handle Input/output parameter.
     */
    void unloadLibrary(void* handle);
};

using CreatePluginFunc = BackendPlugin* (*)();

#ifndef THEMIS_PLUGIN_EXPORT
#ifdef _WIN32
    #define THEMIS_PLUGIN_EXPORT __declspec(dllexport)
#else
    #define THEMIS_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif
#endif

#define THEMIS_DEFINE_PLUGIN(PluginClass) \
    extern "C" THEMIS_PLUGIN_EXPORT themis::acceleration::BackendPlugin* CreateBackendPlugin() { \
        return new PluginClass(); \
    }

} // namespace acceleration
} // namespace themis
