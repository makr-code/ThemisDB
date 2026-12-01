#include <gtest/gtest.h>

#include "llm/inference_admission.h"
#include "llm/llm_api_contract.h"
#include "llm/llm_plugin_manager.h"

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace themis::llm {
namespace {

class BlockingGate {
public:
    void enterAndWait() {
        std::unique_lock<std::mutex> lock(mutex_);
        ++active_;
        condition_.notify_all();
        condition_.wait(lock, [this] { return released_; });
        --active_;
    }

    bool waitForActive(size_t count) {
        std::unique_lock<std::mutex> lock(mutex_);
        return condition_.wait_for(lock, std::chrono::seconds(5), [this, count] {
            return active_ >= count;
        });
    }

    void release() {
        std::lock_guard<std::mutex> lock(mutex_);
        released_ = true;
        condition_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable condition_;
    size_t active_ = 0;
    bool released_ = false;
};

class AdmissionTestPlugin final : public ILLMPlugin {
public:
    explicit AdmissionTestPlugin(
        std::string model_id,
        std::shared_ptr<BlockingGate> gate = {})
        : model_id_(std::move(model_id)), gate_(std::move(gate)) {}

    bool loadModel(const std::string&, const json&) override { return true; }
    void unloadModel() override {}
    std::optional<ModelInfo> getModelInfo() const override {
        ModelInfo info;
        info.model_id = model_id_;
        info.name = model_id_;
        return info;
    }
    bool isModelLoaded() const override { return true; }
    bool loadLoRA(const std::string&, const std::string&, float) override { return true; }
    bool unloadLoRA(const std::string&) override { return true; }
    std::vector<LoRAInfo> listLoRAs() const override { return {}; }
    InferenceResponse generate(const InferenceRequest&) override {
        if (throw_on_generate) {
            throw std::runtime_error("injected generation failure");
        }
        if (gate_) {
            gate_->enterAndWait();
        }
        InferenceResponse response;
        response.success = true;
        return response;
    }
    InferenceResponse generateRAG(const RAGContext&,
                                  const InferenceRequest&) override {
        return generate({});
    }
    std::vector<float> embed(const std::string&) override { return {1.0F}; }
    LLMCapabilities getCapabilities() const override {
        LLMCapabilities capabilities;
        capabilities.gpu_accelerated = gpu;
        return capabilities;
    }
    std::optional<InferenceMemoryEstimate> estimatePeakInferenceVram(
        const InferenceRequest&, InferenceWorkload workload) const override {
        last_workload = workload;
        return estimate;
    }
    json getMemoryStats() const override { return {}; }
    json getPerformanceStats() const override { return {}; }
    std::vector<uint8_t> exportLoRA(const std::string&) override { return {}; }
    bool importLoRA(const std::string&, const std::vector<uint8_t>&) override { return true; }

    bool gpu = false;
    bool throw_on_generate = false;
    std::optional<InferenceMemoryEstimate> estimate;
    mutable std::optional<InferenceWorkload> last_workload;

private:
    std::string model_id_;
    std::shared_ptr<BlockingGate> gate_;
};

TEST(LLMInferenceAdmissionTest, ManagerAndDirectDispatchSharePerModelLimit) {
    auto gate = std::make_shared<BlockingGate>();
    auto& manager = LLMPluginManager::instance();
    const std::string name = "admission-manager-direct-test";
    manager.registerPlugin(name, std::make_unique<AdmissionTestPlugin>(name, gate));
    auto* plugin = manager.getPlugin(name);
    ASSERT_NE(plugin, nullptr);

    std::vector<std::thread> requests;
    requests.emplace_back([&] {
        InferenceRequest request;
        request.model_id = name;
        EXPECT_NO_THROW((void)manager.generate(request));
    });
    if (!gate->waitForActive(1)) {
        gate->release();
        requests.front().join();
        manager.unregisterPlugin(name);
        FAIL() << "Manager dispatch did not enter the backend";
    }
    for (size_t i = 0; i < 3; ++i) {
        requests.emplace_back([&] {
            InferenceRequest request;
            EXPECT_NO_THROW((void)plugin->managedGenerate(request));
        });
    }
    if (!gate->waitForActive(4)) {
        gate->release();
        for (auto& request : requests) {
            request.join();
        }
        manager.unregisterPlugin(name);
        FAIL() << "Four same-model requests did not enter the backend";
    }

    InferenceRequest rejected_request;
    rejected_request.model_id = name;
    EXPECT_THROW((void)plugin->managedGenerate(rejected_request),
                 InferenceAdmissionRejected);

    gate->release();
    for (auto& request : requests) {
        request.join();
    }
    manager.unregisterPlugin(name);
}

TEST(LLMInferenceAdmissionTest, GlobalLimitRejectsNinthDistinctModel) {
    auto gate = std::make_shared<BlockingGate>();
    std::vector<std::unique_ptr<AdmissionTestPlugin>> plugins;
    std::vector<std::thread> requests;
    plugins.reserve(kMaxConcurrentInferenceRequests + 1);
    requests.reserve(kMaxConcurrentInferenceRequests);
    for (size_t i = 0; i <= kMaxConcurrentInferenceRequests; ++i) {
        plugins.push_back(std::make_unique<AdmissionTestPlugin>(
            "admission-global-model-" + std::to_string(i), gate));
    }
    for (size_t i = 0; i < kMaxConcurrentInferenceRequests; ++i) {
        requests.emplace_back([&, i] {
            InferenceRequest request;
            EXPECT_NO_THROW((void)plugins[i]->managedGenerate(request));
        });
    }
    if (!gate->waitForActive(kMaxConcurrentInferenceRequests)) {
        gate->release();
        for (auto& request : requests) {
            request.join();
        }
        FAIL() << "Global admission did not reach its configured limit";
    }

    InferenceRequest rejected_request;
    EXPECT_THROW(
        (void)plugins.back()->managedGenerate(rejected_request),
        InferenceAdmissionRejected);

    gate->release();
    for (auto& request : requests) {
        request.join();
    }
}

TEST(LLMInferenceAdmissionTest, GpuAdmissionFailsClosedAndAggregatesDeviceReservations) {
    AdmissionTestPlugin plugin("admission-gpu-model");
    plugin.gpu = true;
    InferenceRequest request;

    EXPECT_THROW((void)plugin.managedGenerate(request), InferenceAdmissionRejected);

    plugin.estimate = InferenceMemoryEstimate{"gpu-0", 60, 100};
    {
        InferenceAdmissionLease reservation(
            plugin, request, InferenceWorkload::Generation);
        EXPECT_THROW(
            InferenceAdmissionLease(plugin, request, InferenceWorkload::Embedding),
            InferenceAdmissionRejected);
    }

    EXPECT_NO_THROW((void)plugin.managedGenerate(request));
    EXPECT_EQ(plugin.managedEmbed("embedding").size(), 1u);
    ASSERT_TRUE(plugin.last_workload.has_value());
    EXPECT_EQ(*plugin.last_workload, InferenceWorkload::Embedding);

    plugin.estimate = InferenceMemoryEstimate{"gpu-0", 101, 100};
    EXPECT_THROW((void)plugin.managedGenerate(request), InferenceAdmissionRejected);
}

TEST(LLMInferenceAdmissionTest, ExceptionsReleaseCountAndGpuReservations) {
    AdmissionTestPlugin plugin("admission-exception-model");
    plugin.gpu = true;
    plugin.estimate = InferenceMemoryEstimate{"gpu-1", 25, 50};
    plugin.throw_on_generate = true;
    InferenceRequest request;

    EXPECT_THROW((void)plugin.managedGenerate(request), std::runtime_error);
    plugin.throw_on_generate = false;
    EXPECT_NO_THROW((void)plugin.managedGenerate(request));
}

} // namespace
} // namespace themis::llm
