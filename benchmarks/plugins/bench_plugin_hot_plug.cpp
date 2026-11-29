/**
 * @file bench_plugin_hot_plug.cpp
 * @brief Performance benchmarks for Plugin Hot-Plug Monitoring
 * 
 * Benchmarks filesystem monitoring overhead, event handling latency,
 * and concurrent plugin operations under hot-plug monitoring.
 * 
 * @author ThemisDB Team
 * @date January 2026
 */

#include <benchmark/benchmark.h>
#include "plugins/plugin_manager.h"
#include "plugins/plugin_hot_plug_monitor.h"
#include "plugins/plugin_interface.h"
#include "../benchmark_cleanup.h"
#include <nlohmann/json.hpp>
#include <exception>
#include <filesystem>
#include <fstream>
#include <thread>
#include <chrono>
#include <vector>
#include <memory>

using namespace themis::plugins;
using json = nlohmann::json;
namespace fs = std::filesystem;

// ============================================================================
// Benchmark Configuration Constants
// ============================================================================

// Debounce wait time from monitor implementation (500ms) + margin
constexpr int DEBOUNCE_WAIT_MS = 600;

// ============================================================================
// Benchmark Fixtures
// ============================================================================

class HotPlugBenchmarkFixture : public benchmark::Fixture {
public:
    std::string test_dir = {};
    std::unique_ptr<themis::bench::ScopedBenchmarkDirectory> directory;
    PluginManager* manager = nullptr;
    
    void SetUp(benchmark::State& state) override {
        try {
            directory = std::make_unique<themis::bench::ScopedBenchmarkDirectory>(
                fs::temp_directory_path(), "themis_hotplug_bench");
            test_dir = directory->path().string();
            manager = &PluginManager::instance();
            manager->disableHotPlug();
        } catch (const std::exception& error) {
            manager = nullptr;
            directory.reset();
            state.SkipWithError(error.what());
        }
    }
    
    void TearDown(const benchmark::State&) override {
        if (!manager) return;
        manager->disableHotPlug();
        manager->unloadAllPlugins();
        directory.reset();
    }
    
    void createTestManifest(const std::string& name) {
        std::string plugin_dir = test_dir + "/" + name;
        fs::create_directories(plugin_dir);
        
        json manifest = {
            {"name", name},
            {"version", "1.0.0"},
            {"type", "custom"},
            {"description", "Benchmark plugin"},
            {"binary", {
                {"windows", name + ".dll"},
                {"linux", name + ".so"},
                {"macos", name + ".dylib"}
            }},
            {"capabilities", {
                {"thread_safe", true},
                {"streaming", false}
            }},
            {"auto_load", false},
            {"load_priority", 100}
        };
        
        std::string manifest_path = plugin_dir + "/plugin.json";
        std::ofstream file(manifest_path);
        file << manifest.dump(2);
    }
};

// ============================================================================
// Hot-Plug Monitor Lifecycle Benchmarks
// ============================================================================

BENCHMARK_F(HotPlugBenchmarkFixture, EnableDisableMonitoring)(benchmark::State& state) {
    if (!manager) return;
    for (auto _ : state) {
        HotPlugConfig config;
        config.enabled = true;
        config.auto_load = false;
        
        // Benchmark automatically times this section
        bool enabled = manager->enableHotPlug(test_dir, config);
        benchmark::DoNotOptimize(enabled);
        manager->disableHotPlug();
    }
    state.SetLabel("Monitor lifecycle overhead");
}

BENCHMARK_F(HotPlugBenchmarkFixture, MonitoringOverhead)(benchmark::State& state) {
    if (!manager) return;
    HotPlugConfig config;
    config.enabled = true;
    config.auto_load = false;
    config.auto_reload = false;
    config.auto_unload = false;
    
    manager->enableHotPlug(test_dir, config);
    
    // Measure overhead by checking monitor state repeatedly
    // This represents the cost of querying monitoring status
    for (auto _ : state) {
        bool is_enabled = manager->isHotPlugEnabled();
        benchmark::DoNotOptimize(is_enabled);
        
        // Brief CPU-bound work to represent typical application activity
        volatile int sum = 0;
        for (int i = 0; i < 1000; i++) {
            sum += i;
        }
        benchmark::DoNotOptimize(sum);
    }
    
    manager->disableHotPlug();
    state.SetLabel("Background monitoring query overhead");
}

// ============================================================================
// File Detection Latency Benchmarks
// ============================================================================

BENCHMARK_DEFINE_F(HotPlugBenchmarkFixture, FileCreationDetectionLatency)(
    benchmark::State& state) {
    if (!manager) return;
    HotPlugConfig config;
    config.enabled = true;
    config.auto_load = false;
    
    int iteration = 0;
    for (auto _ : state) {
        manager->enableHotPlug(test_dir, config);
        
        auto start = std::chrono::steady_clock::now();
        
        // Create a plugin manifest
        std::string plugin_name = "latency_test_" + std::to_string(iteration++);
        createTestManifest(plugin_name);
        
        // Wait for detection (monitor debounce is 500ms)
        std::this_thread::sleep_for(std::chrono::milliseconds(DEBOUNCE_WAIT_MS));
        
        auto end = std::chrono::steady_clock::now();
        const auto elapsed = std::chrono::duration<double>(end - start).count();
        
        manager->disableHotPlug();
        
        // Clean up
        fs::remove_all(test_dir + "/" + plugin_name);
        
        state.SetIterationTime(elapsed);
    }
    state.SetLabel("File creation detection + debounce");
}
BENCHMARK_REGISTER_F(HotPlugBenchmarkFixture, FileCreationDetectionLatency)
    ->UseManualTime();

BENCHMARK_DEFINE_F(HotPlugBenchmarkFixture, MultipleFileCreations)(benchmark::State& state) {
    if (!manager) return;
    const int num_files = state.range(0);
    double total_elapsed_seconds = 0.0;
    
    for (auto _ : state) {
        HotPlugConfig config;
        config.enabled = true;
        config.auto_load = false;
        
        manager->enableHotPlug(test_dir, config);
        
        auto start = std::chrono::steady_clock::now();
        
        // Create multiple plugin manifests rapidly
        for (int i = 0; i < num_files; i++) {
            createTestManifest("multi_test_" + std::to_string(i));
        }
        
        // Wait for all detections (debounce + margin)
        std::this_thread::sleep_for(std::chrono::milliseconds(DEBOUNCE_WAIT_MS + 100));
        
        auto end = std::chrono::steady_clock::now();
        const auto elapsed = std::chrono::duration<double>(end - start).count();
        total_elapsed_seconds += elapsed;
        
        manager->disableHotPlug();
        
        // Clean up
        for (int i = 0; i < num_files; i++) {
            fs::remove_all(test_dir + "/multi_test_" + std::to_string(i));
        }
        
        state.SetIterationTime(elapsed);
    }
    const auto files_created = state.iterations() * num_files;
    // The automatic rate uses cpu_time; this manual-time benchmark reports its own wall rate.
    state.counters["items_per_second"] = benchmark::Counter(
        static_cast<double>(files_created) / total_elapsed_seconds);
    state.SetLabel("Batch file creation");
}
BENCHMARK_REGISTER_F(HotPlugBenchmarkFixture, MultipleFileCreations)
    ->Arg(1)->Arg(5)->Arg(10)->Arg(50)
    ->UseManualTime();

// ============================================================================
// Configuration Impact Benchmarks
// ============================================================================

BENCHMARK_DEFINE_F(HotPlugBenchmarkFixture, AutoLoadDisabledVsEnabled)(benchmark::State& state) {
    if (!manager) return;
    const bool auto_load = state.range(0);
    
    int iteration = 0;
    for (auto _ : state) {
        HotPlugConfig config;
        config.enabled = true;
        config.auto_load = auto_load;
        
        manager->enableHotPlug(test_dir, config);
        
        std::string plugin_name = "config_test_" + std::to_string(iteration++);
        createTestManifest(plugin_name);
        
        // Wait for processing (debounce time)
        std::this_thread::sleep_for(std::chrono::milliseconds(DEBOUNCE_WAIT_MS));
        
        manager->disableHotPlug();
        
        // Clean up
        fs::remove_all(test_dir + "/" + plugin_name);
    }
    
    state.SetLabel(auto_load ? "auto_load=ON" : "auto_load=OFF");
}
BENCHMARK_REGISTER_F(HotPlugBenchmarkFixture, AutoLoadDisabledVsEnabled)
    ->Arg(0)->Arg(1);

// ============================================================================
// Thread Safety Benchmarks
// ============================================================================

BENCHMARK_F(HotPlugBenchmarkFixture, ConcurrentFileCreations)(benchmark::State& state) {
    if (!manager) return;
    HotPlugConfig config;
    config.enabled = true;
    config.auto_load = false;
    
    manager->enableHotPlug(test_dir, config);
    
    for (auto _ : state) {
        state.PauseTiming();
        std::vector<std::thread> threads;
        const int num_threads = 4;
        
        state.ResumeTiming();
        
        // Create files from multiple threads
        for (int t = 0; t < num_threads; t++) {
            threads.emplace_back([this, t]() {
                createTestManifest("concurrent_" + std::to_string(t));
            });
        }
        
        for (auto& thread : threads) {
            thread.join();
        }
        
        // Wait for all detections (debounce + margin for thread coordination)
        std::this_thread::sleep_for(std::chrono::milliseconds(DEBOUNCE_WAIT_MS + 100));
        
        state.PauseTiming();
        
        // Clean up
        for (int t = 0; t < num_threads; t++) {
            fs::remove_all(test_dir + "/concurrent_" + std::to_string(t));
        }
        
        state.ResumeTiming();
    }
    
    manager->disableHotPlug();
    state.SetLabel("4 threads creating files");
}

// ============================================================================
// Memory Usage Benchmarks
// ============================================================================

BENCHMARK_DEFINE_F(HotPlugBenchmarkFixture, MonitorMemoryFootprint)(benchmark::State& state) {
    if (!manager) return;
    const int num_watches = state.range(0);
    
    for (auto _ : state) {
        state.PauseTiming();
        
        // Create multiple watch directories
        std::vector<std::string> watch_dirs = {};

        for (int i = 0; i < num_watches; i++) {
            std::string dir = test_dir + "/watch_" + std::to_string(i);
            fs::create_directories(dir);
            watch_dirs.push_back(dir);
        }
        
        state.ResumeTiming();
        
        // Enable monitoring on first directory
        HotPlugConfig config;
        config.enabled = true;
        manager->enableHotPlug(watch_dirs[0], config);
        
        // Keep monitoring active briefly
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        
        manager->disableHotPlug();
        
        state.PauseTiming();
        
        // Clean up
        for (const auto& dir : watch_dirs) {
            fs::remove_all(dir);
        }
        
        state.ResumeTiming();
    }
    
    state.SetLabel("Watch dirs: " + std::to_string(num_watches));
}
BENCHMARK_REGISTER_F(HotPlugBenchmarkFixture, MonitorMemoryFootprint)
    ->Arg(1)->Arg(10)->Arg(100);

// ============================================================================
// Stress Test Benchmarks
// ============================================================================

BENCHMARK_F(HotPlugBenchmarkFixture, RapidEnableDisable)(benchmark::State& state) {
    if (!manager) return;
    HotPlugConfig config;
    config.enabled = true;
    config.auto_load = false;
    
    for (auto _ : state) {
        manager->enableHotPlug(test_dir, config);
        std::this_thread::sleep_for(std::chrono::microseconds(10));
        manager->disableHotPlug();
    }
    
    state.SetLabel("Enable/disable churn");
}

BENCHMARK_F(HotPlugBenchmarkFixture, MixedOperations)(benchmark::State& state) {
    if (!manager) return;
    HotPlugConfig config;
    config.enabled = true;
    config.auto_load = false;
    
    int iteration = 0;
    
    for (auto _ : state) {
        manager->enableHotPlug(test_dir, config);
        
        // Create a file
        std::string plugin_name = "mixed_" + std::to_string(iteration++);
        createTestManifest(plugin_name);
        
        // Query state
        benchmark::DoNotOptimize(manager->isHotPlugEnabled());
        
        // Wait briefly
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        
        // Disable
        manager->disableHotPlug();
        
        // Clean up
        fs::remove_all(test_dir + "/" + plugin_name);
    }
    
    state.SetLabel("Mixed enable/create/query/disable");
}

// ============================================================================
// Main
// ============================================================================

BENCHMARK_MAIN();
