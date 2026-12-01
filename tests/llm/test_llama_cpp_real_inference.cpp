/**
 * @file test_llama_cpp_real_inference.cpp
 * @brief End-to-end real-inference integration tests for LlamaCppPlugin and LlamaWrapper.
 *
 * Test groups
 * ───────────
 *   A – Plugin load lifecycle
 *   B – Real generate()
 *   C – Real streaming via stream_callback / generateStream()
 *   D – Real embeddings via LlamaCppPlugin::embed()
 *   E – Error & edge cases
 *
 * Model discovery
 * ───────────────
 *   1. THEMIS_TEST_MODEL_PATH environment variable
 *   2. Filesystem scan: ./models/, ../models/, ../../models/ for well-known
 *      TinyLlama GGUF filenames.
 *
 * Skip policy
 * ───────────
 *   • THEMIS_ENABLE_LLM not defined → every test GTEST_SKIP()s immediately.
 *   • No GGUF model found        → every test GTEST_SKIP()s with a hint.
 *   • Model found + flag set     → real llama.cpp inference executes.
 *
 * @note Do NOT add stub / simulation paths to this file.  Its sole purpose is
 *       to validate real llama.cpp inference.  Stub-mode tests live in
 *       src/llama_cpp/tests/test_llama_cpp_plugin.cpp.
 *
 * @author ThemisDB Team
 * @date 2026
 */

#ifndef THEMIS_TEST_BUILD
#define THEMIS_TEST_BUILD 1
#endif

#include <gtest/gtest.h>
#include <chrono>
#include <filesystem>
#include <cstdlib>
#include <atomic>
#include <cmath>
#include <memory>
#include <numeric>
#include <string>
#include <vector>
#include <spdlog/spdlog.h>
#include "llama_cpp/llama_cpp_plugin.h"

#ifdef THEMIS_ENABLE_LLM
#include "llm/llm_plugin_interface.h"
#include "utils/checksum_utils.h"
#endif

using namespace themis;
#ifdef THEMIS_ENABLE_LLM
using LlamaPlugin = themis::llamacpp::LlamaCppPlugin;

using namespace themis::llamacpp;
using namespace themis::llm;
#endif

// ═══════════════════════════════════════════════════════════
// Test fixture
// ═══════════════════════════════════════════════════════════

class LlamaCppRealInferenceTest : public ::testing::Test {
protected:
    void SetUp() override {
        const char* env_path = std::getenv("THEMIS_TEST_MODEL_PATH");
        if (env_path && std::filesystem::exists(env_path)) {
            model_path_      = env_path;
            model_available_ = true;
            spdlog::info("[LlamaCppRealInferenceTest] model from env: {}", model_path_);
        } else {
            for (const auto& root : {".", "./models", "../models", "../../models"}) {
                for (const auto& name : {
                        "TinyLlama-1.1B-Chat-v1.0.gguf",
                        "tinyllama-1.1b-chat-v1.0.gguf",
                        "tinyllama-1.1b-chat-v1.0.Q4_K_M.gguf",
                        "tinyllama_1.1b.gguf",
                        "test_model.gguf"}) {
                    auto p = std::filesystem::path(root) / name;
                    if (std::filesystem::exists(p) && std::filesystem::is_regular_file(p)) {
                        model_path_      = p.string();
                        model_available_ = true;
                        spdlog::info("[LlamaCppRealInferenceTest] found model: {}", model_path_);
                        break;
                    }
                }
                if (model_available_) {
                  break;
                }
            }
        }
        const bool require_model =
            requireRealModel(std::getenv("THEMIS_REQUIRE_REAL_MODEL"));
        if (!model_available_ && require_model) {
            ADD_FAILURE() << "Real-model evidence required but no GGUF fixture was found";
            return;
        }
        if (!model_available_) {
            spdlog::warn("[LlamaCppRealInferenceTest] no GGUF model found — all real-inference tests will be skipped.");
            spdlog::info("  Set THEMIS_TEST_MODEL_PATH or place a GGUF file in ./models/");
        }
#ifdef THEMIS_ENABLE_LLM
        if (model_available_) {
            actual_model_sha256_ = themis::utils::calculateSHA256(model_path_);
            ::testing::Test::RecordProperty("fixture_sha256", actual_model_sha256_);
            const char* expected = std::getenv("THEMIS_TEST_MODEL_SHA256");
            if (expected && *expected && actual_model_sha256_ != expected) {
                ADD_FAILURE() << "GGUF fixture SHA-256 mismatch: expected=" << expected
                              << " actual=" << actual_model_sha256_;
            } else if (require_model && (!expected || !*expected)) {
                ADD_FAILURE() << "THEMIS_TEST_MODEL_SHA256 is required for real-model evidence";
            }
        }
#else
        if (require_model) {
            ADD_FAILURE() << "Real-model evidence required but THEMIS_ENABLE_LLM is disabled";
        }
#endif
    }

    void TearDown() override {}

    static bool requireRealModel(const char* value) {
        return value && std::string(value) == "1";
    }

#ifdef THEMIS_ENABLE_LLM
    /**
     * Create a loaded LlamaCppPlugin.
     * @param[out] plugin  Plugin to initialise.
     * @return true on successful loadModel().
     */
    bool makePlugin(LlamaPlugin& plugin, int n_ctx = 512, int n_batch = 128) {
        nlohmann::json cfg;
        cfg["n_ctx"]   = n_ctx;
        cfg["n_batch"] = n_batch;
        return plugin.loadModel(model_path_, cfg);
    }

    /** Build a simple InferenceRequest. */
    static llm::InferenceRequest makeReq(
            const std::string& prompt,
            int max_tokens    = 16,
            float temperature = 0.0f) {
        llm::InferenceRequest req;
        req.prompt      = prompt;
        req.max_tokens  = max_tokens;
        req.temperature = temperature;
        return req;
    }

    /** Compute L2 distance between two float vectors of equal size. */
    static double l2Distance(const std::vector<float>& a, const std::vector<float>& b) {
        if (a.size() != b.size() || a.empty()) {
          return 0.0;
        }
        double sum = 0.0;
        for (size_t i = 0; i < a.size(); ++i) {
            double diff = static_cast<double>(a[i] - b[i]);
            sum += diff * diff;
        }
        return std::sqrt(sum);
    }
#endif

    std::string model_path_;
    std::string actual_model_sha256_;
    bool model_available_ = false;
};

// ═══════════════════════════════════════════════════════════
// Group A – Plugin load lifecycle
// ═══════════════════════════════════════════════════════════

/** A1: loadModel() returns true for a valid GGUF file. */
TEST_F(LlamaCppRealInferenceTest, A1_LoadModel_ReturnsTrue) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    EXPECT_TRUE(makePlugin(plugin)) << "loadModel() should return true for a valid GGUF";
#endif
}

/** A2: isModelLoaded() is true after a successful load. */
TEST_F(LlamaCppRealInferenceTest, A2_IsModelLoaded_TrueAfterLoad) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));
    EXPECT_TRUE(plugin.isModelLoaded()) << "isModelLoaded() should be true after loadModel()";
#endif
}

/** A3: getModelInfo() returns valid info with a non-empty model_id. */
TEST_F(LlamaCppRealInferenceTest, A3_GetModelInfo_ValidInfo) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));
    auto info = plugin.getModelInfo();
    ASSERT_TRUE(info.has_value()) << "getModelInfo() should return a value when model is loaded";
    EXPECT_FALSE(info->model_id.empty()) << "model_id should not be empty";
    spdlog::info("[A3] model_id={} context_length={}", info->model_id, info->context_length);
#endif
}

/** A4: unloadModel() causes isModelLoaded() to return false. */
TEST_F(LlamaCppRealInferenceTest, A4_UnloadModel_IsLoadedFalse) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));
    plugin.unloadModel();
    EXPECT_FALSE(plugin.isModelLoaded()) << "isModelLoaded() should be false after unloadModel()";
#endif
}

// ═══════════════════════════════════════════════════════════
// Group B – Real generate()
// ═══════════════════════════════════════════════════════════

/** B1: generate() with a simple prompt returns success=true. */
TEST_F(LlamaCppRealInferenceTest, B1_Generate_SuccessTrue) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));
    auto resp = plugin.generate(makeReq("Hello, world!", 16));
    EXPECT_TRUE(resp.success) << "generate() should succeed. error=" << resp.error_message;
#endif
}

/** B2: Generated text field is non-empty. */
TEST_F(LlamaCppRealInferenceTest, B2_Generate_TextNonEmpty) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));
    auto resp = plugin.generate(makeReq("The capital of France is", 8));
    ASSERT_TRUE(resp.success) << resp.error_message;
    EXPECT_FALSE(resp.text.empty()) << "Generated text should not be empty";
    spdlog::info("[B2] text='{}'", resp.text);
#endif
}

/** B3: tokens_generated > 0. */
TEST_F(LlamaCppRealInferenceTest, B3_Generate_TokensGeneratedPositive) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));
    auto resp = plugin.generate(makeReq("One plus one equals", 8));
    ASSERT_TRUE(resp.success) << resp.error_message;
    EXPECT_GT(resp.tokens_generated, 0) << "tokens_generated should be > 0";
    spdlog::info("[B3] tokens_generated={}", resp.tokens_generated);
#endif
}

/** B4: generate() with max_tokens=1 produces at most a few tokens. */
TEST_F(LlamaCppRealInferenceTest, B4_Generate_MaxTokens1_LimitRespected) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));
    auto resp = plugin.generate(makeReq("The sky is", /*max_tokens=*/1));
    ASSERT_TRUE(resp.success) << resp.error_message;
    // Allow a tiny overrun (EOS can cause off-by-one in some backends)
    EXPECT_LE(resp.tokens_generated, 4) << "max_tokens=1 should produce very few tokens";
    spdlog::info("[B4] tokens_generated={} text='{}'", resp.tokens_generated, resp.text);
#endif
}

/** B5: Two calls with same prompt + temperature=0.0 produce identical output. */
TEST_F(LlamaCppRealInferenceTest, B5_Generate_Deterministic_Temperature0) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));
    const auto req = makeReq("Count: one two three", 12, 0.0f);
    auto resp1 = plugin.generate(req);
    auto resp2 = plugin.generate(req);
    ASSERT_TRUE(resp1.success) << "First call failed: " << resp1.error_message;
    ASSERT_TRUE(resp2.success) << "Second call failed: " << resp2.error_message;
    EXPECT_EQ(resp1.text, resp2.text)
        << "Deterministic generation (temp=0) must produce identical output";
    spdlog::info("[B5] deterministic output='{}'", resp1.text);
#endif
}

// ═══════════════════════════════════════════════════════════
// Group C – Real streaming
// ═══════════════════════════════════════════════════════════

/** C1: generate() with stream_callback delivers at least 1 token via callback. */
TEST_F(LlamaCppRealInferenceTest, C1_Streaming_CallbackReceivesTokens) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));

    std::atomic<int> token_count{0};
    auto req = makeReq("Hello streaming world", 16, 0.0f);
    req.stream_callback = [&token_count](const std::string& /*token*/) {
        token_count.fetch_add(1, std::memory_order_relaxed);
    };

    auto resp = plugin.generate(req);
    ASSERT_TRUE(resp.success) << resp.error_message;
    EXPECT_GT(token_count.load(), 0) << "stream_callback should have been called at least once";
    spdlog::info("[C1] stream callback calls={}", token_count.load());
#endif
}

TEST_F(LlamaCppRealInferenceTest, C1b_Streaming_CancellationStopsInference) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));

    auto cancelled = std::make_shared<std::atomic<bool>>(false);
    auto req = makeReq("Explain cooperative cancellation in detail.", 32, 0.0f);
    req.cancellation_token = cancelled;
    req.stream_callback = [&cancelled](const std::string&) {
        cancelled->store(true, std::memory_order_release);
    };

    const auto response = plugin.generate(req);
    EXPECT_FALSE(response.success);
    EXPECT_EQ(response.error_message, "Request cancelled");
#endif
}

/** C2: Concatenated callback tokens equal the final response.text. */
TEST_F(LlamaCppRealInferenceTest, C2_Streaming_ConcatenatedTokensMatchText) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));

    std::string streamed = {};
    auto req = makeReq("The answer is", 12, 0.0f);
    req.stream_callback = [&streamed](const std::string& token) {
        streamed += token;
    };

    auto resp = plugin.generate(req);
    ASSERT_TRUE(resp.success) << resp.error_message;
    EXPECT_EQ(streamed, resp.text)
        << "Concatenated stream tokens should equal response.text";
    spdlog::info("[C2] streamed='{}' resp.text='{}'", streamed, resp.text);
#endif
}

/** C3: generateStream() convenience method works and produces non-empty text. */
TEST_F(LlamaCppRealInferenceTest, C3_GenerateStream_ConvenienceMethod) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));

    std::string streamed = {};
    std::function<void(const std::string&)> cb = [&streamed](const std::string& token) {
        streamed += token;
    };

    auto resp = plugin.generateStream(makeReq("The sky is", 12, 0.0f), cb);
    ASSERT_TRUE(resp.success) << resp.error_message;
    EXPECT_FALSE(resp.text.empty()) << "generateStream() should return non-empty text";
    EXPECT_EQ(streamed, resp.text) << "Stream tokens should match response text";
    spdlog::info("[C3] generateStream text='{}'", resp.text);
#endif
}

// ═══════════════════════════════════════════════════════════
// Group D – Real embeddings
// ═══════════════════════════════════════════════════════════

/** D1: embed() returns a vector with dimension > 0. */
TEST_F(LlamaCppRealInferenceTest, D1_Embed_DimensionPositive) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));

    auto emb = plugin.embed("Hello world");
    ASSERT_FALSE(emb.empty()) << "embed() should return a non-empty vector";
    double norm_squared = 0.0;
    for (const float value : emb) {
        ASSERT_TRUE(std::isfinite(value));
        norm_squared += static_cast<double>(value) * value;
    }
    EXPECT_NEAR(std::sqrt(norm_squared), 1.0, 1e-4);
    spdlog::info("[D1] embedding dim={}", emb.size());
#endif
}

/** D2: Embedding dimension is consistent across two calls. */
TEST_F(LlamaCppRealInferenceTest, D2_Embed_DimensionConsistent) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));

    auto emb1 = plugin.embed("First sentence.");
    auto emb2 = plugin.embed("Second sentence.");
    ASSERT_FALSE(emb1.empty());
    ASSERT_FALSE(emb2.empty());
    EXPECT_EQ(emb1.size(), emb2.size())
        << "Embedding dimension should be constant across calls";
    spdlog::info("[D2] dim={}", emb1.size());
#endif
}

/** D3: Different prompts produce different embeddings (L2 distance > 0). */
TEST_F(LlamaCppRealInferenceTest, D3_Embed_DifferentPromptsAreDifferent) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));

    auto emb_a = plugin.embed("The cat sat on the mat.");
    auto emb_repeat = plugin.embed("The cat sat on the mat.");
    auto emb_b = plugin.embed("Quantum computing leverages superposition.");
    ASSERT_FALSE(emb_a.empty());
    ASSERT_FALSE(emb_repeat.empty());
    ASSERT_FALSE(emb_b.empty());
    ASSERT_EQ(emb_a.size(), emb_repeat.size());
    ASSERT_EQ(emb_a.size(), emb_b.size());
    EXPECT_LT(l2Distance(emb_a, emb_repeat), 1e-5);
    double dist = l2Distance(emb_a, emb_b);
    EXPECT_GT(dist, 0.0)
        << "Different prompts should produce different embeddings (L2 dist > 0)";
    spdlog::info("[D3] L2 distance between embeddings={}", dist);
#endif
}

TEST_F(LlamaCppRealInferenceTest, D4_EmbeddingIdentityMatchesLoadedModel) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));
    const auto embedding = plugin.embedIdentified("Model identity check");
    const auto sha256 = themis::utils::calculateSHA256(model_path_);
    ASSERT_EQ(sha256.size(), 64u);
    EXPECT_EQ(embedding.model_id, "sha256:" + sha256 + ":llama-final-token-l2-v1");
    ASSERT_FALSE(embedding.embedding.empty());
    plugin.unloadModel();
    EXPECT_THROW((void)plugin.embedIdentified("Model identity check"), std::runtime_error);
#endif
}

// ═══════════════════════════════════════════════════════════
// Group E – Error & edge cases
// ═══════════════════════════════════════════════════════════

/** E1: generate() with an empty prompt does not crash; returns gracefully. */
TEST_F(LlamaCppRealInferenceTest, E1_EmptyPrompt_GracefulReturn) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));

    // An empty prompt may succeed or fail, but must not hang / crash.
    auto resp = plugin.generate(makeReq("", 8));
    // No assertion on success — behaviour is implementation-defined for empty input.
    // We only assert the call returned at all.
    spdlog::info("[E1] empty prompt: success={} error='{}' text='{}'",
                 resp.success, resp.error_message, resp.text);
    SUCCEED() << "generate() with empty prompt completed without crashing";
#endif
}

/** E2: generate() with max_tokens=0 does not hang. */
TEST_F(LlamaCppRealInferenceTest, E2_MaxTokensZero_DoesNotHang) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));

    auto resp = plugin.generate(makeReq("Hello", /*max_tokens=*/0));
    // Must complete in finite time (timeout handled by CTest TIMEOUT).
    spdlog::info("[E2] max_tokens=0: success={} tokens_generated={} text='{}'",
                 resp.success, resp.tokens_generated, resp.text);
    SUCCEED() << "generate() with max_tokens=0 completed without hanging";
#endif
}

/** E3: Unloaded plugin returns success=false with a non-empty error_message. */
TEST_F(LlamaCppRealInferenceTest, E3_UnloadedPlugin_ErrorResponse) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    // This test intentionally does NOT load a model — it only verifies the
    // error path, so no model_available_ check is needed.
    LlamaPlugin plugin;  // freshly constructed, model NOT loaded

    auto resp = plugin.generate(makeReq("Hello", 8));
    EXPECT_FALSE(resp.success)
        << "generate() on unloaded plugin should return success=false";
    EXPECT_FALSE(resp.error_message.empty())
        << "generate() on unloaded plugin should return a non-empty error_message";
    spdlog::info("[E3] unloaded error_message='{}'", resp.error_message);
#endif
}

// ═══════════════════════════════════════════════════════════
// Group F – ThemisDB backend control contract
// ═══════════════════════════════════════════════════════════

/** F1: An expired request deadline is rejected before inference or streaming. */
TEST_F(LlamaCppRealInferenceTest, F1_ExpiredDeadline_FailsClosedBeforeInference) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));

    std::atomic<int> callback_count{0};
    auto req = makeReq("This request must not reach inference.", 8);
    req.trace_id = "0123456789abcdef0123456789abcdef";
    req.span_id = "0123456789abcdef";
    req.deadline = std::chrono::steady_clock::time_point::min();
    req.stream_callback = [&callback_count](const std::string&) {
        callback_count.fetch_add(1, std::memory_order_relaxed);
    };

    const auto response = plugin.generate(req);
    EXPECT_FALSE(response.success);
    EXPECT_EQ(response.error_message, "Request deadline exceeded");
    EXPECT_EQ(response.trace_id, req.trace_id);
    EXPECT_EQ(response.span_id, req.span_id);
    EXPECT_EQ(callback_count.load(std::memory_order_relaxed), 0);
#endif
}

/** F2: A pre-cancelled request is rejected before inference or streaming. */
TEST_F(LlamaCppRealInferenceTest, F2_PreCancelledRequest_FailsClosedBeforeInference) {
#ifndef THEMIS_ENABLE_LLM
    GTEST_SKIP() << "LLM support not enabled (THEMIS_ENABLE_LLM not set)";
#else
    if (!model_available_) {
        GTEST_SKIP() << "Real inference test requires GGUF model (set THEMIS_TEST_MODEL_PATH)";
    }
    LlamaPlugin plugin;
    ASSERT_TRUE(makePlugin(plugin));

    std::atomic<int> callback_count{0};
    auto req = makeReq("This request must not reach inference.", 8);
    req.trace_id = "fedcba9876543210fedcba9876543210";
    req.span_id = "fedcba9876543210";
    req.cancellation_token = std::make_shared<const std::atomic<bool>>(true);
    req.stream_callback = [&callback_count](const std::string&) {
        callback_count.fetch_add(1, std::memory_order_relaxed);
    };

    const auto response = plugin.generate(req);
    EXPECT_FALSE(response.success);
    EXPECT_EQ(response.error_message, "Request cancelled");
    EXPECT_EQ(response.trace_id, req.trace_id);
    EXPECT_EQ(response.span_id, req.span_id);
    EXPECT_EQ(callback_count.load(std::memory_order_relaxed), 0);
#endif
}
