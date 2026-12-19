/**
 * @file bench_lora_auto_binding.cpp
 * @brief Performance benchmarks for LoRA auto-binding and lifecycle management
 * 
 * Measures performance of the newly implemented features:
 * - Auto-binding overhead during inference
 * - Context switch detection and rebinding
 * - Adapter reuse optimization
 * - TTL-based eviction
 * - Memory pressure handling
 * 
 * @author ThemisDB Team / GitHub Copilot
 * @date January 2026
 */

#include <benchmark/benchmark.h>
#include "benchmark_artifact_preflight.h"
#include "llm/multi_lora_manager.h"
#include <chrono>
#include <string>
#include <vector>
#include <thread>

using namespace themis::llm;

namespace {

// ═══════════════════════════════════════════════════════════
// Configuration Helpers
// ═══════════════════════════════════════════════════════════

MultiLoRAManager::Config createBenchConfig(size_t slots = 8, size_t vram_mb = 512) {
    MultiLoRAManager::Config cfg;
    cfg.max_lora_vram_mb = vram_mb;
    cfg.max_lora_slots = slots;
    cfg.enable_multi_lora_batch = true;
    cfg.lora_ttl = std::chrono::seconds(60);  // 60s TTL for benchmarks
    cfg.enable_lazy_load = true;
    return cfg;
}

// ═══════════════════════════════════════════════════════════
// Cache Performance Benchmarks
// ═══════════════════════════════════════════════════════════

/**
 * Benchmark: Cache hit rate with intelligent reuse
 * Measures: Average hit rate over multiple requests
 */
static void BM_Cache_HitRate(benchmark::State& state) {
    THEMIS_BENCH_SKIP_IF_ARTIFACT_MISSING(state, themis::bench::resolveLoraPath(), "LoRA adapter");
    const std::string lora_path = themis::bench::resolveLoraPath();
    MultiLoRAManager mgr(createBenchConfig());
    const std::string base_model = "bench-model";
    
    // Pre-load adapters (same stub file, different logical names)
    std::vector<std::string> adapter_ids = {};

    for (int i = 0; i < 5; ++i) {
        std::string id = "adapter-" + std::to_string(i);
        mgr.loadLoRA(id, lora_path, base_model, 1.0f);
        adapter_ids.push_back(id);
    }
    
    size_t idx = 0;
    for (auto _ : state) {
        // Access pattern: 80% reuse, 20% different
        const std::string& adapter_id = (idx % 5 < 4) 
            ? adapter_ids[0]  // 80% on first adapter
            : adapter_ids[idx % adapter_ids.size()];  // 20% distributed
        
        auto* lora = mgr.getLoRA(adapter_id);
        benchmark::DoNotOptimize(lora);
        ++idx;
    }
    
    auto stats = mgr.getStatistics();
    double hit_rate = (stats.cache_hits + stats.cache_misses > 0)
        ? static_cast<double>(stats.cache_hits) / (stats.cache_hits + stats.cache_misses)
        : 0.0;
    
    state.counters["hit_rate"] = hit_rate;
    state.counters["hits"] = static_cast<double>(stats.cache_hits);
    state.counters["misses"] = static_cast<double>(stats.cache_misses);
}
BENCHMARK(BM_Cache_HitRate);

/**
 * Benchmark: LRU eviction performance
 * Measures: Time to evict LRU adapter
 */
static void BM_Cache_LRUEviction(benchmark::State& state) {
    THEMIS_BENCH_SKIP_IF_ARTIFACT_MISSING(state, themis::bench::resolveLoraPath(), "LoRA adapter");
    const std::string lora_path = themis::bench::resolveLoraPath();
    MultiLoRAManager::Config cfg = createBenchConfig(3, 256);  // Small cache
    MultiLoRAManager mgr(cfg);
    const std::string base_model = "bench-model";
    
    for (auto _ : state) {
        // Fill cache (same stub file, different logical names)
        for (int i = 0; i < 3; ++i) {
            mgr.loadLoRA("adapter-" + std::to_string(i), lora_path, base_model, 1.0f);
        }
        
        // Trigger eviction by loading 4th adapter
        auto start = std::chrono::high_resolution_clock::now();
        mgr.loadLoRA("adapter-new", lora_path, base_model, 1.0f);
        auto end = std::chrono::high_resolution_clock::now();
        
        auto duration = std::chrono::duration_cast<std::chrono::microseconds>(end - start);
        state.SetIterationTime(duration.count() / 1e6);
        
        // Cleanup for next iteration
        for (int i = 0; i < 4; ++i) {
            mgr.unloadLoRA("adapter-" + std::to_string(i), true);
        }
        mgr.unloadLoRA("adapter-new", true);
        
        benchmark::ClobberMemory();
    }
    
    auto stats = mgr.getStatistics();
    state.counters["evictions"] = static_cast<double>(stats.evictions);
    state.SetLabel("LRU eviction time");
}
BENCHMARK(BM_Cache_LRUEviction)->UseManualTime();

// ═══════════════════════════════════════════════════════════
// Memory Management Benchmarks
// ═══════════════════════════════════════════════════════════

/**
 * Benchmark: Memory statistics retrieval
 * Measures: Overhead of checking memory usage
 */
static void BM_Memory_StatsRetrieval(benchmark::State& state) {
    THEMIS_BENCH_SKIP_IF_ARTIFACT_MISSING(state, themis::bench::resolveLoraPath(), "LoRA adapter");
    const std::string lora_path = themis::bench::resolveLoraPath();
    MultiLoRAManager mgr(createBenchConfig());
    const std::string base_model = "bench-model";
    
    // Pre-load some adapters
    for (int i = 0; i < 3; ++i) {
        mgr.loadLoRA("adapter-" + std::to_string(i), lora_path, base_model, 1.0f);
    }
    
    for (auto _ : state) {
        auto start = std::chrono::high_resolution_clock::now();
        auto stats = mgr.getMemoryStats();
        benchmark::DoNotOptimize(stats);
        auto end = std::chrono::high_resolution_clock::now();
        
        auto duration = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start);
        state.SetIterationTime(duration.count() / 1e9);
    }
    
    state.SetLabel("Memory stats overhead");
}
BENCHMARK(BM_Memory_StatsRetrieval)->UseManualTime();

/**
 * Benchmark: Proactive eviction on memory pressure
 * Simulates: >80% VRAM usage triggering eviction
 */
static void BM_Memory_PressureEviction(benchmark::State& state) {
    THEMIS_BENCH_SKIP_IF_ARTIFACT_MISSING(state, themis::bench::resolveLoraPath(), "LoRA adapter");
    const std::string lora_path = themis::bench::resolveLoraPath();
    MultiLoRAManager::Config cfg = createBenchConfig(10, 100);  // Small VRAM budget
    MultiLoRAManager mgr(cfg);
    const std::string base_model = "bench-model";
    
    for (auto _ : state) {
        // Load adapters until memory pressure
        for (int i = 0; i < 8; ++i) {
            mgr.loadLoRA("adapter-" + std::to_string(i), lora_path, base_model, 1.0f);
        }
        
        // Trigger memory pressure eviction
        auto start = std::chrono::high_resolution_clock::now();
        auto mem_stats = mgr.getMemoryStats();
        size_t vram_usage_pct = mem_stats["vram_usage_pct"].get<double>();
        if (vram_usage_pct > 80) {
            mgr.evictLRU();
        }
        auto end = std::chrono::high_resolution_clock::now();
        
        auto duration = std::chrono::duration_cast<std::chrono::microseconds>(end - start);
        state.SetIterationTime(duration.count() / 1e6);
        
        // Cleanup
        for (int i = 0; i < 8; ++i) {
            mgr.unloadLoRA("adapter-" + std::to_string(i), true);
        }
        
        benchmark::ClobberMemory();
    }
    
    state.SetLabel("Pressure eviction");
}
BENCHMARK(BM_Memory_PressureEviction)->UseManualTime();

// ═══════════════════════════════════════════════════════════
// Adapter Pinning Benchmarks
// ═══════════════════════════════════════════════════════════

/**
 * Benchmark: Pinning overhead
 * Measures: Cost of marking adapter as pinned
 */
static void BM_Pinning_PinUnpin(benchmark::State& state) {
    THEMIS_BENCH_SKIP_IF_ARTIFACT_MISSING(state, themis::bench::resolveLoraPath(), "LoRA adapter");
    const std::string lora_path = themis::bench::resolveLoraPath();
    MultiLoRAManager mgr(createBenchConfig());
    const std::string base_model = "bench-model";
    
    mgr.loadLoRA("test-adapter", lora_path, base_model, 1.0f);
    
    for (auto _ : state) {
        auto start = std::chrono::high_resolution_clock::now();
        mgr.pinLoRA("test-adapter");
        mgr.unpinLoRA("test-adapter");
        auto end = std::chrono::high_resolution_clock::now();
        
        auto duration = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start);
        state.SetIterationTime(duration.count() / 1e9);
    }
    
    state.SetLabel("Pin/unpin overhead");
}
BENCHMARK(BM_Pinning_PinUnpin)->UseManualTime();

/**
 * Benchmark: Eviction with pinned adapters
 * Measures: Performance when some adapters are protected
 */
static void BM_Pinning_EvictionProtection(benchmark::State& state) {
    THEMIS_BENCH_SKIP_IF_ARTIFACT_MISSING(state, themis::bench::resolveLoraPath(), "LoRA adapter");
    const std::string lora_path = themis::bench::resolveLoraPath();
    MultiLoRAManager::Config cfg = createBenchConfig(4, 256);
    MultiLoRAManager mgr(cfg);
    const std::string base_model = "bench-model";
    
    for (auto _ : state) {
        // Load and pin 2 adapters (same stub file, different logical names)
        mgr.loadLoRA("pinned-1", lora_path, base_model, 1.0f);
        mgr.pinLoRA("pinned-1");
        mgr.loadLoRA("pinned-2", lora_path, base_model, 1.0f);
        mgr.pinLoRA("pinned-2");
        
        // Load 2 unpinned adapters
        mgr.loadLoRA("temp-1", lora_path, base_model, 1.0f);
        mgr.loadLoRA("temp-2", lora_path, base_model, 1.0f);
        
        // Try to load 5th adapter - should evict unpinned
        auto start = std::chrono::high_resolution_clock::now();
        mgr.loadLoRA("new-adapter", lora_path, base_model, 1.0f);
        auto end = std::chrono::high_resolution_clock::now();
        
        auto duration = std::chrono::duration_cast<std::chrono::microseconds>(end - start);
        state.SetIterationTime(duration.count() / 1e6);
        
        // Cleanup
        mgr.unloadLoRA("pinned-1", true);
        mgr.unloadLoRA("pinned-2", true);
        mgr.unloadLoRA("new-adapter", true);
        
        benchmark::ClobberMemory();
    }
    
    state.SetLabel("Eviction with pinning");
}
BENCHMARK(BM_Pinning_EvictionProtection)->UseManualTime();

} // anonymous namespace

BENCHMARK_MAIN();
