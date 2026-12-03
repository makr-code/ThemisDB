/**
 * @file test_whisper_plugin_registrar.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.1
 * @note Maturity: Preview (#7558)
 * @note Score: 95/100
 * @note Status: Preview - not production/GA
 * @note This block is auto-generated and will be overwritten.
 */

#include <gtest/gtest.h>
#include "whisper/whisper_plugin_registrar.h"
#include "whisper/whisper_plugin.h"
#include "plugins/plugin_interface.h"
#include <nlohmann/json.hpp>
#include <string>

using namespace themis::whisper;
using namespace themis::plugins;
using json = nlohmann::json;

// ── Group A – WhisperPluginRegistrar::createPlugin ────────────────────────────

TEST(WhisperPluginRegistrarTests, A1_CreatePluginStubMode) {
    auto plugin = WhisperPluginRegistrar::createPlugin({});
    ASSERT_NE(plugin, nullptr);
    // Stub mode: no model_path → plugin not initialized
    EXPECT_FALSE(plugin->isInitialized());
}

TEST(WhisperPluginRegistrarTests, A2_CreatePluginEmptyModelPath) {
    json cfg; cfg["model_path"] = "";
    auto plugin = WhisperPluginRegistrar::createPlugin(cfg);
    ASSERT_NE(plugin, nullptr);
    // Empty path is treated as stub mode
    EXPECT_FALSE(plugin->isInitialized());
}

TEST(WhisperPluginRegistrarTests, A3_CreatePluginWithModelPath) {
    json cfg;
    cfg["model_path"] = "/stub/ggml-base.bin";
    cfg["allow_stub_backend"] = true;
    auto plugin = WhisperPluginRegistrar::createPlugin(cfg);
    ASSERT_NE(plugin, nullptr);
#if defined(THEMIS_WHISPER_STUB_MODE) && !defined(THEMIS_ENABLE_WHISPER)
    EXPECT_TRUE(plugin->isInitialized());
#else
    EXPECT_FALSE(plugin->isInitialized());
#endif
}

// ── Group B – WhisperPluginRegistrar::createAdapter ──────────────────────────

TEST(WhisperPluginRegistrarTests, B1_CreateAdapterNotNull) {
    auto adapter = WhisperPluginRegistrar::createAdapter({});
    ASSERT_NE(adapter, nullptr);
}

TEST(WhisperPluginRegistrarTests, B2_AdapterTypeIsAudioProcessing) {
    auto adapter = WhisperPluginRegistrar::createAdapter({});
    ASSERT_NE(adapter, nullptr);
    EXPECT_EQ(adapter->getType(), PluginType::AUDIO_PROCESSING);
}

TEST(WhisperPluginRegistrarTests, B3_AdapterGetInstanceReturnsWhisperPlugin) {
    auto adapter = WhisperPluginRegistrar::createAdapter({});
    ASSERT_NE(adapter, nullptr);
    void* instance = adapter->getInstance();
    ASSERT_NE(instance, nullptr);
    auto* plugin = static_cast<WhisperPlugin*>(instance);
    EXPECT_NE(plugin, nullptr);
}

// ── Group C – WhisperPluginAdapter IThemisPlugin ─────────────────────────────

TEST(WhisperPluginRegistrarTests, C1_AdapterNameAndVersion) {
    auto adapter = WhisperPluginRegistrar::createAdapter({});
    ASSERT_NE(adapter, nullptr);
    EXPECT_STREQ(adapter->getName(), "whisper");
    EXPECT_STREQ(adapter->getVersion(), "2.3.0");
}

TEST(WhisperPluginRegistrarTests, C2_AdapterCapabilitiesThreadSafe) {
    auto adapter = WhisperPluginRegistrar::createAdapter({});
    ASSERT_NE(adapter, nullptr);
    const auto caps = adapter->getCapabilities();
    EXPECT_TRUE(caps.thread_safe);
    EXPECT_TRUE(caps.supports_streaming);
    EXPECT_FALSE(caps.supports_batching);
}

TEST(WhisperPluginRegistrarTests, C3_AdapterInitializeAndShutdownCycle) {
    auto adapter = WhisperPluginRegistrar::createAdapter({});
    ASSERT_NE(adapter, nullptr);

    // initialize with a stub model path
    json cfg; cfg["model_path"] = "/stub/ggml-base.bin";
#if defined(THEMIS_WHISPER_STUB_MODE) && !defined(THEMIS_ENABLE_WHISPER)
    cfg["allow_stub_backend"] = true;
    EXPECT_TRUE(adapter->initialize(cfg.dump().c_str()));
    EXPECT_TRUE(
        static_cast<WhisperPlugin*>(adapter->getInstance())->isInitialized());
#else
    EXPECT_FALSE(adapter->initialize(cfg.dump().c_str()));
    EXPECT_FALSE(
        static_cast<WhisperPlugin*>(adapter->getInstance())->isInitialized());
#endif

    auto* plugin = static_cast<WhisperPlugin*>(adapter->getInstance());
    ASSERT_NE(plugin, nullptr);
    auto* const original_plugin = plugin;
    adapter->shutdown();
    plugin = static_cast<WhisperPlugin*>(adapter->getInstance());
    EXPECT_EQ(plugin, original_plugin);
    EXPECT_FALSE(plugin->isInitialized());
}

// ── Group D – WhisperPluginRegistrar::defaultReloadCallback ──────────────────

TEST(WhisperPluginRegistrarTests, D1_DefaultReloadCallbackStubMode) {
    auto cb = WhisperPluginRegistrar::defaultReloadCallback();
    WhisperPlugin plugin;
    EXPECT_FALSE(cb(plugin, {}));
    EXPECT_FALSE(plugin.isInitialized());
}

TEST(WhisperPluginRegistrarTests, D2_DefaultReloadCallbackWithPath) {
    auto cb = WhisperPluginRegistrar::defaultReloadCallback();
    WhisperPlugin plugin;
    json cfg; cfg["model_path"] = "/stub/ggml-small.bin";
#if defined(THEMIS_WHISPER_STUB_MODE) && !defined(THEMIS_ENABLE_WHISPER)
    // #7558: stub backend needs explicit runtime opt-in; without it initialization fails closed.
    EXPECT_FALSE(cb(plugin, cfg));
    cfg["allow_stub_backend"] = true;
    EXPECT_TRUE(cb(plugin, cfg));
    EXPECT_TRUE(plugin.isInitialized());
#else
    EXPECT_FALSE(cb(plugin, cfg));
    EXPECT_FALSE(plugin.isInitialized());
#endif
}

TEST(WhisperPluginRegistrarTests, D3_DefaultReloadCallbackEmptyPath) {
    auto cb = WhisperPluginRegistrar::defaultReloadCallback();
    WhisperPlugin plugin;
    json cfg; cfg["model_path"] = "";
    EXPECT_FALSE(cb(plugin, cfg));
    EXPECT_FALSE(plugin.isInitialized());
}
