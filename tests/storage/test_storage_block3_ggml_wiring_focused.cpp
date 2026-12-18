#include <gtest/gtest.h>

#include <memory>
#include <vector>

#ifdef THEMIS_ENABLE_GGML_BRIDGE
#include "storage/ggml_tensor_bridge.h"
#include "storage/tensor_network_storage_engine.h"
#endif

namespace themis::storage {

#ifdef THEMIS_ENABLE_GGML_BRIDGE

namespace {

class BridgeBackendGuard : public ::testing::Test {
protected:
    void TearDown() override {
        GgmlTensorBridge::clearGgmlAllocFn();
        GgmlTensorBridge::clearPrefetchFn();
        GgmlTensorBridge::clearTypeRegistrationFn();
    }
};

std::shared_ptr<TensorNetworkStorageEngine> makeTensorStorage(const TensorFieldKey& key) {
    auto backend = std::make_shared<InMemoryTensorBackend>();
    TensorStorageConfig cfg;
    cfg.quant_type = QuantizationType::NONE;
    cfg.tt_config.eps = 0.01;
    auto engine = std::make_shared<TensorNetworkStorageEngine>(backend, cfg);
    const std::vector<float> values{1.0f, 2.0f, 3.0f, 4.0f};
    const std::vector<std::size_t> shape{2, 2};
    EXPECT_TRUE(engine->put(key, values, shape));
    return engine;
}

} // namespace

TEST_F(BridgeBackendGuard, MapFailsClosedWhenAllocatorPathUnavailable) {
    GgmlTensorBridge::clearGgmlAllocFn();

    TensorFieldKey key{"tenant", "collection", "field"};
    auto storage = makeTensorStorage(key);
    GgmlTensorBridge bridge(storage);

    auto handle = bridge.map(nullptr, key, 0);
    EXPECT_FALSE(handle.valid());
    EXPECT_EQ(handle.ggmlTensor(), nullptr);
}

TEST_F(BridgeBackendGuard, InjectedAllocatorReceivesPopulatedTensorValues) {
    TensorFieldKey key{"tenant", "collection", "injected"};
    auto storage = makeTensorStorage(key);
    auto* sentinel = reinterpret_cast<ggml_tensor*>(0x1);
    std::vector<float> copied;
    GgmlTensorBridge::setGgmlAllocFn(
        [sentinel, &copied](ggml_context*, const float* values, std::size_t count) {
            copied.assign(values, values + count);
            return sentinel;
        });

    GgmlTensorBridge bridge(storage);
    auto handle = bridge.map(nullptr, key, 0);

    ASSERT_TRUE(handle.valid());
    EXPECT_EQ(handle.ggmlTensor(), sentinel);
    ASSERT_EQ(copied.size(), 4u);
    EXPECT_FLOAT_EQ(copied.front(), 1.0f);
    EXPECT_FLOAT_EQ(copied.back(), 4.0f);
}

#if !defined(THEMIS_HAS_IO_URING)
TEST_F(BridgeBackendGuard, PrefetchFailsClosedWithoutConfiguredBackend) {
    GgmlTensorBridge::clearPrefetchFn();

    TensorFieldKey key{"tenant", "collection", "field"};
    auto storage = makeTensorStorage(key);
    GgmlTensorBridge bridge(storage);

    EXPECT_THROW(bridge.prefetch(key, 0), std::runtime_error);
}
#endif

TEST_F(BridgeBackendGuard, InjectedPrefetchBackendIsUsed) {
    GgmlTensorBridge::clearPrefetchFn();
    TensorFieldKey seen;
    uint64_t seen_version = 0;
    GgmlTensorBridge::setPrefetchFn(
        [&seen, &seen_version](const TensorFieldKey& key, uint64_t version) {
            seen = key;
            seen_version = version;
        });

    TensorFieldKey key{"tenant", "collection", "prefetch"};
    GgmlTensorBridge bridge(makeTensorStorage(key));
    bridge.prefetch(key, 7);
    EXPECT_EQ(seen.field, key.field);
    EXPECT_EQ(seen_version, 7u);
}

#if !defined(THEMIS_HAS_GGML)
TEST_F(BridgeBackendGuard, TypeRegistrationFailsClosedWithoutConfiguredBackend) {
    GgmlTensorBridge::clearTypeRegistrationFn();
    EXPECT_THROW((void)registerGgmlTypeTT(), std::runtime_error);
}
#endif

TEST_F(BridgeBackendGuard, InjectedTypeRegistrationBackendIsUsed) {
    GgmlTensorBridge::setTypeRegistrationFn([] { return 4242; });
    EXPECT_EQ(registerGgmlTypeTT(), 4242);
}

#endif // THEMIS_ENABLE_GGML_BRIDGE

} // namespace themis::storage
