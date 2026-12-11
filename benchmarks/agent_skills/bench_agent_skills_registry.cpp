#include "agent_skills/skill_registry.h"

#include <benchmark/benchmark.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
using themis::llm::SkillRegistry;
using themis::llm::SkillRegistryOptions;

constexpr std::size_t kPackageCount = 1000;
constexpr std::string_view kInstructions = "Use the documented process.\n";

[[nodiscard]] double nearestRankP95(const std::vector<double>& samples) {
    if (samples.empty()) {
        return 0.0;
    }
    auto ordered = samples;
    std::sort(ordered.begin(), ordered.end());
    const auto rank = static_cast<std::size_t>(
        std::ceil(0.95 * static_cast<double>(ordered.size())));
    return ordered[rank > 0 ? rank - 1 : 0];
}

class SkillRegistryFixture : public benchmark::Fixture {
public:
    void SetUp(const benchmark::State& state) override {
        auto& mutable_state = const_cast<benchmark::State&>(state);
        static std::atomic_uint64_t sequence{0};
        root_ = fs::temp_directory_path() /
            ("themis_agent_skills_benchmark_" +
             std::to_string(std::chrono::steady_clock::now()
                                .time_since_epoch()
                                .count()) +
             "_" + std::to_string(sequence.fetch_add(1)));
        const auto packages = root_ / "skills";
        std::error_code filesystem_error;
        fs::create_directories(packages, filesystem_error);
        if (filesystem_error) {
            mutable_state.SkipWithError("could not create benchmark fixture");
            return;
        }

        manifest_bytes_ = 0;
        for (std::size_t index = 0; index < kPackageCount; ++index) {
            const auto name = "skill-" + std::to_string(index);
            const auto package = packages / name;
            fs::create_directories(package, filesystem_error);
            if (filesystem_error) {
                mutable_state.SkipWithError("could not create benchmark package");
                return;
            }
            std::ofstream manifest(package / "SKILL.md", std::ios::binary);
            if (!manifest.is_open()) {
                mutable_state.SkipWithError("could not open benchmark manifest");
                return;
            }
            manifest << "---\nname: " << name << "\ndescription: Guide for " << name
                     << ".\n---\n" << kInstructions;
            manifest.close();
            manifest_bytes_ += static_cast<std::size_t>(
                fs::file_size(package / "SKILL.md", filesystem_error));
            if (filesystem_error) {
                mutable_state.SkipWithError("could not inspect benchmark manifest");
                return;
            }
        }

        SkillRegistryOptions options;
        options.roots = {packages};
        registry_ = std::make_unique<SkillRegistry>(std::move(options));
    }

    void TearDown(const benchmark::State&) override {
        registry_.reset();
        std::error_code ignored;
        fs::remove_all(root_, ignored);
    }

protected:
    void addContext(benchmark::State& state) const {
        state.counters["packages"] = benchmark::Counter(
            static_cast<double>(kPackageCount),
            benchmark::Counter::kIsIterationInvariant);
        state.counters["manifest_bytes"] = benchmark::Counter(
            static_cast<double>(manifest_bytes_),
            benchmark::Counter::kIsIterationInvariant);
    }

    std::unique_ptr<SkillRegistry> registry_;

private:
    fs::path root_;
    std::size_t manifest_bytes_ = 0;
};

BENCHMARK_DEFINE_F(SkillRegistryFixture, RefreshThousandPackages)
(benchmark::State& state) {
    for (auto _ : state) {
        const auto refreshed = registry_->refresh();
        if (!refreshed || *refreshed != kPackageCount) {
            state.SkipWithError("registry refresh failed");
            break;
        }
        benchmark::DoNotOptimize(refreshed);
    }
    addContext(state);
}
BENCHMARK_REGISTER_F(SkillRegistryFixture, RefreshThousandPackages)
    ->UseRealTime()
    ->Unit(benchmark::kMillisecond)
    ->Iterations(1)
    ->Repetitions(20)
    ->ComputeStatistics("p95", nearestRankP95);

BENCHMARK_DEFINE_F(SkillRegistryFixture, ListThousandPackages)
(benchmark::State& state) {
    const auto refreshed = registry_->refresh();
    if (!refreshed || *refreshed != kPackageCount) {
        state.SkipWithError("registry setup refresh failed");
        return;
    }
    for (auto _ : state) {
        const auto listed = registry_->list();
        if (!listed || listed->size() != kPackageCount) {
            state.SkipWithError("registry list failed");
            break;
        }
        benchmark::DoNotOptimize(listed);
    }
    addContext(state);
}
BENCHMARK_REGISTER_F(SkillRegistryFixture, ListThousandPackages)
    ->UseRealTime()
    ->Unit(benchmark::kMillisecond)
    ->Iterations(1)
    ->Repetitions(20)
    ->ComputeStatistics("p95", nearestRankP95);

BENCHMARK_DEFINE_F(SkillRegistryFixture, LoadSelectedPackage)
(benchmark::State& state) {
    const auto refreshed = registry_->refresh();
    if (!refreshed || *refreshed != kPackageCount) {
        state.SkipWithError("registry setup refresh failed");
        return;
    }
    for (auto _ : state) {
        const auto loaded = registry_->load("skill-999");
        if (!loaded || loaded->instructions != kInstructions) {
            state.SkipWithError("registry load failed");
            break;
        }
        benchmark::DoNotOptimize(loaded);
    }
    addContext(state);
}
BENCHMARK_REGISTER_F(SkillRegistryFixture, LoadSelectedPackage)
    ->UseRealTime()
    ->Unit(benchmark::kMicrosecond)
    ->Iterations(1)
    ->Repetitions(20)
    ->ComputeStatistics("p95", nearestRankP95);

} // namespace
