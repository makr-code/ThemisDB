/**
 * @file bench_embedded_llm.cpp
 * @brief Google Benchmark suite for EmbeddedLLM performance
 * 
 * Measures throughput, latency, and resource usage of LLM operations.
 * 
 * @author ThemisDB Team / GitHub Copilot
 * @date January 2026
 */

#include <benchmark/benchmark.h>
#include "benchmark_artifact_preflight.h"
#include "llm/embedded_llm.h"
#include <cstdlib>
#include <string>
#include <vector>

using namespace themis::llm;

// ═══════════════════════════════════════════════════════════
// Setup & Helpers
// ═══════════════════════════════════════════════════════════

static bool InitLLM(benchmark::State& state) {
    static bool initialized = false;
    static std::string initialization_error;
    if (!initialized) {
        const char* configured_model = std::getenv("THEMIS_LLM_MODEL_PATH");
        const char* configured_dir = std::getenv("THEMIS_MODEL_DIR");
        if ((!configured_model || !*configured_model) &&
            (!configured_dir || !*configured_dir)) {
            initialization_error =
                "Optional embedded-LLM benchmark skipped: set "
                "THEMIS_LLM_MODEL_PATH or THEMIS_MODEL_DIR to opt in.";
        } else {
            const auto model_path = themis::bench::resolveModelPath();
            if (model_path.empty()) {
                initialization_error =
                    "Configured embedded-LLM model did not resolve to a GGUF artifact.";
            } else {
                EmbeddedLLM::Config config;
                config.model_path = model_path;
                config.n_gpu_layers = 0;
                config.n_ctx = 2048;
                try {
                    EmbeddedLLMManager::instance().initialize(config);
                } catch (const std::exception& error) {
                    initialization_error =
                        "Embedded-LLM initialization failed: " +
                        std::string(error.what());
                }
                if (initialization_error.empty() &&
                    !EmbeddedLLMManager::instance().get().isReady()) {
                    initialization_error =
                        "Configured embedded-LLM model failed to initialize.";
                }
            }
        }
        initialized = true;
    }
    if (!initialization_error.empty()) {
        if (initialization_error.find("opt in") != std::string::npos) {
            state.SkipWithMessage(initialization_error.c_str());
        } else {
            state.SkipWithError(initialization_error.c_str());
        }
        return false;
    }
    return true;
}

// ═══════════════════════════════════════════════════════════
// Text Generation Benchmarks
// ═══════════════════════════════════════════════════════════

static void BM_LLM_Generation_Latency(benchmark::State& state) {
    if (!InitLLM(state)) return;
    int max_tokens = state.range(0);
    
    for (auto _ : state) {
        auto result = THEMIS_LLM().generate("Count slowly", max_tokens);
        if (result.empty()) {
            state.SkipWithError("EmbeddedLLM generation returned no output");
            return;
        }
        benchmark::DoNotOptimize(result);
    }
    
    state.SetItemsProcessed(state.iterations() * max_tokens);
}

BENCHMARK(BM_LLM_Generation_Latency)
    ->Arg(10)->Arg(50)->Arg(100)->Arg(500)
    ->Unit(benchmark::kMillisecond);

static void BM_LLM_Generation_Throughput(benchmark::State& state) {
    if (!InitLLM(state)) return;
    int num_requests = state.range(0);
    int tokens_per = state.range(1);
    
    for (auto _ : state) {
        for (int i = 0; i < num_requests; ++i) {
            auto result = THEMIS_LLM().generate("test prompt", tokens_per);
            if (result.empty()) {
                state.SkipWithError("EmbeddedLLM throughput generation returned no output");
                return;
            }
            benchmark::DoNotOptimize(result);
        }
    }
    
    state.SetItemsProcessed(state.iterations() * num_requests * tokens_per);
}

BENCHMARK(BM_LLM_Generation_Throughput)
    ->Args({10, 50})->Args({50, 100})->Args({100, 200})
    ->Unit(benchmark::kMillisecond);

// ═══════════════════════════════════════════════════════════
// Embeddings Benchmarks
// ═══════════════════════════════════════════════════════════

static void BM_LLM_Embeddings(benchmark::State& state) {
    if (!InitLLM(state)) return;
    int num_words = state.range(0);
    
    std::string text = {};
    for (int i = 0; i < num_words; ++i) {
        text += "word" + std::to_string(i) + " ";
    }
    
    for (auto _ : state) {
        try {
            auto embedding = THEMIS_LLM_EMBED(text);
            benchmark::DoNotOptimize(embedding);
        } catch (const std::exception& error) {
            const std::string message(error.what());
            if (message.find("exceeds loaded context") != std::string::npos) {
                state.SkipWithMessage(error.what());
            } else {
                state.SkipWithError(error.what());
            }
            break;
        }
    }
    
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK(BM_LLM_Embeddings)
    ->Arg(10)->Arg(100)->Arg(1000)
    ->Unit(benchmark::kMicrosecond);

static void BM_LLM_Embeddings_Batch(benchmark::State& state) {
    if (!InitLLM(state)) return;
    int batch_size = state.range(0);
    
    std::vector<std::string> texts = {};

    for (int i = 0; i < batch_size; ++i) {
        texts.push_back("Sample text number " + std::to_string(i));
    }
    
    for (auto _ : state) {
        for (const auto& text : texts) {
            try {
                auto embedding = THEMIS_LLM_EMBED(text);
                benchmark::DoNotOptimize(embedding);
            } catch (const std::exception& error) {
                state.SkipWithError(error.what());
                return;
            }
        }
    }
    
    state.SetItemsProcessed(state.iterations() * batch_size);
}

BENCHMARK(BM_LLM_Embeddings_Batch)
    ->Arg(10)->Arg(100)->Arg(1000)
    ->Unit(benchmark::kMillisecond);

// ═══════════════════════════════════════════════════════════
// Chat Benchmarks
// ═══════════════════════════════════════════════════════════

static void BM_LLM_Chat_MultiTurn(benchmark::State& state) {
    if (!InitLLM(state)) return;
    int num_turns = state.range(0);
    
    std::vector<ChatMessage> messages;
    messages.push_back({ChatRole::System, "You are helpful"});
    
    for (auto _ : state) {
        messages.clear();
        messages.push_back({ChatRole::System, "You are helpful"});
        
        for (int i = 0; i < num_turns; ++i) {
            messages.push_back({ChatRole::User, "Question " + std::to_string(i)});
            auto response = THEMIS_LLM_CHAT(messages);
            if (response.empty()) {
                state.SkipWithError(
                    "EmbeddedLLM chat exceeded the model context or returned no output");
                return;
            }
            // Keep multi-turn history inside the configured 2048-token model
            // window; generation itself remains real, but past assistant turns
            // are representative concise chat summaries rather than unbounded
            // repetitions of the same long completion.
            constexpr size_t kMaxRetainedAssistantChars = 128;
            messages.push_back({ChatRole::Assistant,
                                response.substr(0, kMaxRetainedAssistantChars)});
            benchmark::DoNotOptimize(response);
        }
    }
    
    state.SetItemsProcessed(state.iterations() * num_turns);
    state.SetLabel("bounded_history_128_chars");
}

BENCHMARK(BM_LLM_Chat_MultiTurn)
    ->Arg(1)->Arg(5)->Arg(10)
    ->Unit(benchmark::kMillisecond);

// ═══════════════════════════════════════════════════════════
// Streaming Benchmarks
// ═══════════════════════════════════════════════════════════

static void BM_LLM_Streaming(benchmark::State& state) {
    if (!InitLLM(state)) return;
    int max_tokens = state.range(0);
    
    for (auto _ : state) {
        std::vector<std::string> tokens;
        auto callback = [&tokens](const std::string& token) {
            tokens.push_back(token);
        };
        
        THEMIS_LLM().generateStreaming("Test prompt", callback, max_tokens);
        benchmark::DoNotOptimize(tokens);
    }
    
    state.SetItemsProcessed(state.iterations() * max_tokens);
}

BENCHMARK(BM_LLM_Streaming)
    ->Arg(50)->Arg(100)->Arg(500)
    ->Unit(benchmark::kMillisecond);

// ═══════════════════════════════════════════════════════════
// Concurrent Access Benchmarks
// ═══════════════════════════════════════════════════════════

static void BM_LLM_Concurrent_Requests(benchmark::State& state) {
    if (!InitLLM(state)) return;
    
    for (auto _ : state) {
        auto result = THEMIS_LLM_GENERATE("concurrent test");
        benchmark::DoNotOptimize(result);
    }
    
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK(BM_LLM_Concurrent_Requests)
    ->ThreadRange(1, 16)
    ->Unit(benchmark::kMillisecond);

// ═══════════════════════════════════════════════════════════
// Memory Usage Benchmark
// ═══════════════════════════════════════════════════════════

static void BM_LLM_Memory_Usage(benchmark::State& state) {
    if (!InitLLM(state)) return;
    
    for (auto _ : state) {
        state.PauseTiming();
        std::string prompt = "Memory test prompt " + std::to_string(state.iterations());
        state.ResumeTiming();
        
        auto result = THEMIS_LLM_GENERATE(prompt);
        benchmark::DoNotOptimize(result);
    }
}

BENCHMARK(BM_LLM_Memory_Usage)
    ->Iterations(100)
    ->Unit(benchmark::kMillisecond);

// Main function
BENCHMARK_MAIN();
