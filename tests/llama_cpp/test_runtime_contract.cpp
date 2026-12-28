#include <gtest/gtest.h>

#include "llama_cpp/llama_cpp_plugin.h"
#include "llama_cpp/llama_cpp_registrar.h"
#include "llm/llm_plugin_manager.h"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

using namespace themis::llamacpp;
using namespace themis::llm;

TEST(LlamaCppRuntimeContractTests, RejectsMissingConfiguredModel) {
    LlamaCppPlugin plugin;
    EXPECT_FALSE(plugin.loadModel(
        "tests/llama_cpp/fixtures/model-does-not-exist.gguf", {}));
    EXPECT_FALSE(plugin.isModelLoaded());
    EXPECT_FALSE(plugin.hasRealRuntimeLoaded());
    EXPECT_FALSE(plugin.getModelInfo().has_value());
}

TEST(LlamaCppRuntimeContractTests, RejectsEmptyProductionRuntime) {
    LlamaCppPlugin plugin;
    EXPECT_FALSE(plugin.loadModel("", {}));
    EXPECT_FALSE(plugin.isModelLoaded());
}

TEST(LlamaCppRuntimeContractTests, RejectsInvalidResourceConfiguration) {
    LlamaCppPlugin plugin;
    EXPECT_FALSE(plugin.loadModel(
        "tests/llama_cpp/fixtures/model-does-not-exist.gguf",
        {{"n_ctx", 64}, {"n_batch", 0}, {"n_threads", -1}}));
    EXPECT_FALSE(plugin.isModelLoaded());
}

TEST(LlamaCppRuntimeContractTests, RejectsDigestOptInWithoutExpectedDigest) {
    LlamaCppPlugin plugin;
    EXPECT_FALSE(plugin.loadModel(
        "tests/llama_cpp/fixtures/model-does-not-exist.gguf",
        {{"verify_model_digest", true}}));
    EXPECT_FALSE(plugin.isModelLoaded());
}

#ifdef THEMIS_LLM_ENABLED
TEST(LlamaCppRuntimeContractTests, FailedLoadIsNotRegistered) {
    auto& manager = LLMPluginManager::instance();
    const std::string name = "llama_cpp_failed_contract_probe";
    manager.unregisterPlugin(name);

    EXPECT_FALSE(LlamaCppPluginRegistrar::registerWithLLMManager(
        manager, name,
        {{"model_path",
          "tests/llama_cpp/fixtures/model-does-not-exist.gguf"}}));
    EXPECT_FALSE(manager.hasPlugin(name));
}
#endif

TEST(LlamaCppRuntimeContractTests, BackendUnavailableDraftPathFailsClosed) {
    LlamaCppPlugin plugin;
    InferenceRequest request;
    request.prompt = "draft";
    const auto opened =
        plugin.openDraftGenerationSession(request, 1);
    EXPECT_EQ(opened.outcome.status, MultiTokenStatus::UNSUPPORTED);
    EXPECT_EQ(opened.session, nullptr);
}

TEST(LlamaCppRuntimeContractTests, AdapterImportCannotSucceedWithoutRuntime) {
    LlamaCppPlugin plugin;
    const std::vector<uint8_t> gguf_header{
        'G', 'G', 'U', 'F', 0, 0, 0, 0};
    EXPECT_FALSE(plugin.importLoRA("adapter", gguf_header));
}
