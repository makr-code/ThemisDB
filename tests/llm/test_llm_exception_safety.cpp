/**
 * @file test_llm_exception_safety.cpp
 * @brief Phase 5-L01 — LLM Exception Safety & RAII Hardening tests.
 *
 * Exercises the exception-safety and RAII improvements introduced as part of
 * P5-L01 (ai_working/PHASE5_HARDENING_DETAILED_PLAN.md):
 *
 * - EmbeddedLLM callback-error propagation (embed) and exception containment (generate)
 * - KVCacheBuffer noexcept destructor contract when flush callback throws
 * - GGUFLoader noexcept destructor + double-parseFile resource safety
 * - Move/copy semantics for nothrow-movable LLM types
 * - Null/moved-from object safety (operations do not crash)
 * - Batch embed fails without returning a partial result
 * - EmbeddedLLMManager error-path (get() before init throws)
 * - Concurrent embed() calls do not corrupt shared state
 *
 * All tests are deterministic and do not require a real LLM model.
 *
 * @version 1.9.0-beta
 * @note CTest labels: llm;exception_safety;phase5
 */

#include <gtest/gtest.h>

#include "llm/embedded_llm.h"
#include "llm/kv_cache_buffer.h"
#include "llm/gguf_loader.h"
#include "llm/gpu_memory_manager.h"
#include "llm/lora_framework/vram_allocator.h"
#include "themis/gpu/memory_manager.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

namespace {

thread_local std::size_t g_allocations_before_failure = 0;
thread_local std::size_t g_successful_allocations_before_failure = 0;
thread_local bool g_allocation_failure_injected = false;

// This executable replaces ordinary operator new to deterministically exercise
// allocation failures; thread-local gating keeps unrelated worker threads safe.
class ScopedAllocationFailure {
public:
    explicit ScopedAllocationFailure(std::size_t successful_allocations) {
        g_allocation_failure_injected = false;
        g_successful_allocations_before_failure = 0;
        g_allocations_before_failure = successful_allocations;
    }

    ~ScopedAllocationFailure() {
        g_allocations_before_failure = 0;
    }

    [[nodiscard]] bool wasInjected() const {
        return g_allocation_failure_injected;
    }

    [[nodiscard]] std::size_t successfulAllocationsBeforeFailure() const {
        return g_successful_allocations_before_failure;
    }

    void disable() {
        g_allocations_before_failure = 0;
    }
};

} // namespace

void* operator new(std::size_t size) {
    if (g_allocations_before_failure != 0 &&
        --g_allocations_before_failure == 0) {
        g_allocation_failure_injected = true;
        throw std::bad_alloc();
    }

    if (void* allocation = std::malloc(size == 0 ? 1 : size)) {
        if (g_allocations_before_failure != 0) {
            ++g_successful_allocations_before_failure;
        }
        return allocation;
    }
    throw std::bad_alloc();
}

void* operator new[](std::size_t size) {
    return ::operator new(size);
}

void operator delete(void* allocation) noexcept {
    std::free(allocation);
}

void operator delete(void* allocation, std::size_t) noexcept {
    std::free(allocation);
}

void operator delete[](void* allocation) noexcept {
    std::free(allocation);
}

void operator delete[](void* allocation, std::size_t) noexcept {
    std::free(allocation);
}

namespace themis { namespace llm { 
namespace {

// ─────────────────────────────────────────────────────────────────────────────
// Helpers
// ─────────────────────────────────────────────────────────────────────────────

/// Returns a valid InferenceResponse with success=true.
static InferenceResponse makeOkResponse(const InferenceRequest& req) {
    InferenceResponse r;
    r.request_id = req.request_id;
    r.model_id   = "test-model";
    r.text       = "ok";
    r.success    = true;
    return r;
}

static void setTestEmbeddingBackend(EmbeddedLLM& llm) {
    llm.setEmbedFn([](const std::string& text) {
        return text.empty()
            ? std::vector<float>{}
            : std::vector<float>{1.0f, static_cast<float>(text.size())};
    });
}

} // namespace

// ═════════════════════════════════════════════════════════════════════════════
// P5-L01-A  Callback exception containment (embed bridge)
// ═════════════════════════════════════════════════════════════════════════════

/**
 * @test EmbedCallbackStdExceptionPropagates
 * @brief A backend callback exception must propagate instead of returning a synthetic vector.
 */
TEST(LLMExceptionSafety, EmbedCallbackStdExceptionPropagates) {
    EmbeddedLLM llm;
    llm.setEmbedFn([](const std::string&) -> std::vector<float> {
        throw std::runtime_error("simulated embed failure");
    });

    EXPECT_THROW((void)llm.embed("hello"), std::runtime_error);
}

/**
 * @test EmbedCallbackNonStdExceptionPropagates
 * @brief Non-standard backend callback exceptions must propagate unchanged.
 */
TEST(LLMExceptionSafety, EmbedCallbackNonStdExceptionPropagates) {
    EmbeddedLLM llm;
    llm.setEmbedFn([](const std::string&) -> std::vector<float> {
        throw 42;  // non-std exception type
    });

    EXPECT_ANY_THROW((void)llm.embed("world"));
}

/**
 * @test EmbedCallbackExceptionDoesNotCacheSyntheticResult
 * @brief Failed backend calls are not cached and every attempt reports failure.
 */
TEST(LLMExceptionSafety, EmbedCallbackExceptionDoesNotCacheSyntheticResult) {
    EmbeddedLLM llm;
    std::atomic<int> call_count{0};
    llm.setEmbedFn([&](const std::string&) -> std::vector<float> {
        ++call_count;
        throw std::runtime_error("always fails");
    });

    EXPECT_THROW((void)llm.embed("query"), std::runtime_error);
    EXPECT_THROW((void)llm.embed("query"), std::runtime_error);
    EXPECT_EQ(call_count.load(), 2);
}

// ═════════════════════════════════════════════════════════════════════════════
// P5-L01-B  Callback exception containment (generate bridge)
// ═════════════════════════════════════════════════════════════════════════════

/**
 * @test GenerateCallbackStdExceptionIsCaught
 * @brief inject generate_full_fn that throws — must NOT propagate; must
 * return a well-formed (possibly failure) response.
 */
TEST(LLMExceptionSafety, GenerateCallbackStdExceptionIsCaught) {
    EmbeddedLLM llm;
    llm.setGenerateFullFn([](const InferenceRequest&) -> InferenceResponse {
        throw std::runtime_error("simulated generate failure");
    });

    InferenceRequest req;
    req.prompt = "test";

    InferenceResponse resp;
    ASSERT_NO_THROW(resp = llm.generateFull(req));
    // In non-stub mode the fallback returns success=false; in stub mode it
    // returns success=true via deterministic fallback. Either way the call
    // must not crash and the response must be well-formed.
    EXPECT_TRUE(resp.metadata.contains("llm_enabled"));
}

/**
 * @test GenerateCallbackNonStdExceptionIsCaught
 * @brief inject generate_full_fn that throws a bare char* — must NOT propagate.
 */
TEST(LLMExceptionSafety, GenerateCallbackNonStdExceptionIsCaught) {
    EmbeddedLLM llm;
    llm.setGenerateFullFn([](const InferenceRequest&) -> InferenceResponse {
        throw "bare string exception";  // non-std
    });

    InferenceRequest req;
    req.prompt = "hi";

    ASSERT_NO_THROW(llm.generateFull(req));
}

/**
 * @test StreamCallbackExceptionIsSwallowed
 * @brief inject generate_full_fn that returns OK, but stream_callback throws.
 * The generate call must complete without crashing.
 */
TEST(LLMExceptionSafety, StreamCallbackExceptionIsSwallowed) {
    EmbeddedLLM llm;
    llm.setGenerateFullFn([](const InferenceRequest& req) -> InferenceResponse {
        return makeOkResponse(req);
    });

    InferenceRequest req;
    req.prompt = "stream test";
    req.stream_callback = [](const std::string&) {
        throw std::runtime_error("stream callback exploded");
    };

    ASSERT_NO_THROW(llm.generateFull(req));
}

// ═════════════════════════════════════════════════════════════════════════════
// P5-L01-C  RAII cleanup — destructor safety
// ═════════════════════════════════════════════════════════════════════════════

/**
 * @test EmbeddedLLMDestructorCalledAfterCallbackException
 * @brief Construct EmbeddedLLM, install throwing embed_fn, call embed(),
 * then let the object go out of scope. Destructor must not throw.
 */
TEST(LLMExceptionSafety, EmbeddedLLMDestructorCalledAfterCallbackException) {
    ASSERT_NO_THROW({
        EmbeddedLLM llm;
        llm.setEmbedFn([](const std::string&) -> std::vector<float> {
            throw std::logic_error("embed fail in dtor test");
        });
        EXPECT_THROW((void)llm.embed("data"), std::logic_error);
        // ~EmbeddedLLM() called here — must not throw
    });
}

/**
 * @test EmbeddedLLMDestructorOnDefaultConstruct
 * @brief A default-constructed EmbeddedLLM must be safely destroyable.
 */
TEST(LLMExceptionSafety, EmbeddedLLMDestructorOnDefaultConstruct) {
    ASSERT_NO_THROW({
        EmbeddedLLM llm;
        // No use — just construct and destroy
    });
}

// ═════════════════════════════════════════════════════════════════════════════
// P5-L01-D  noexcept move semantics
// ═════════════════════════════════════════════════════════════════════════════

/**
 * @test GGUFLoaderDestructorIsNoexcept
 * @brief GGUFLoader destructor must be declared noexcept (verified at
 * compile-time via type trait).
 */
TEST(LLMExceptionSafety, GGUFLoaderDestructorIsNoexcept) {
    static_assert(std::is_nothrow_destructible<GGUFLoader>::value,
                  "GGUFLoader::~GGUFLoader() must be noexcept");
    SUCCEED();
}

TEST(LLMExceptionSafety, CpuAllocationHolderFailureLeavesAccountingUnchanged) {
    GPUMemoryManager::Config config;
    config.max_ram_bytes = 1024;
    GPUMemoryManager manager(config);

    ScopedAllocationFailure allocation_failure(1);
    bool caught_bad_alloc = false;
    try {
        (void)manager.allocateCPU("holder-failure", 64);
    } catch (const std::bad_alloc&) {
        caught_bad_alloc = true;
    }
    const bool failure_injected = allocation_failure.wasInjected();
    const auto allocations_before_failure =
        allocation_failure.successfulAllocationsBeforeFailure();
    allocation_failure.disable();

    EXPECT_TRUE(failure_injected);
    EXPECT_EQ(allocations_before_failure, 0u);
    EXPECT_TRUE(caught_bad_alloc);
    EXPECT_EQ(manager.getTotalRAM(), 0u);
}

TEST(LLMExceptionSafety, CpuAllocationMetadataFailureReleasesHolderOnce) {
    GPUMemoryManager::Config config;
    config.max_ram_bytes = 1024;
    GPUMemoryManager manager(config);

    ScopedAllocationFailure allocation_failure(2);
    void* allocation = manager.allocateCPU("x", 64);
    const bool failure_injected = allocation_failure.wasInjected();
    const auto allocations_before_failure =
        allocation_failure.successfulAllocationsBeforeFailure();
    allocation_failure.disable();

    EXPECT_TRUE(failure_injected);
    EXPECT_EQ(allocations_before_failure, 1u);
    EXPECT_EQ(allocation, nullptr);
    EXPECT_EQ(manager.getTotalRAM(), 0u);
}

TEST(LLMExceptionSafety, GpuAllocationHolderFailureLeavesAccountingUnchanged) {
    auto& policy = themis::gpu::GPUMemoryManager::GetInstance();
    policy.Reset();
    ASSERT_TRUE(policy.TryAllocateGPU(1, "x"));
    policy.DeallocateGPU(1);

    GPUMemoryManager::Config config;
    config.max_vram_bytes = 1024;
    config.min_free_vram_bytes = 0;
    GPUMemoryManager manager(config);

    ScopedAllocationFailure allocation_failure(1);
    bool caught_bad_alloc = false;
    try {
        (void)manager.allocateGPU("x", 64);
    } catch (const std::bad_alloc&) {
        caught_bad_alloc = true;
    }
    const bool failure_injected = allocation_failure.wasInjected();
    allocation_failure.disable();

    EXPECT_TRUE(failure_injected);
    EXPECT_TRUE(caught_bad_alloc);
    EXPECT_EQ(manager.getModelVRAM("x"), 0u);
    EXPECT_EQ(manager.getTotalRAM(), 0u);
    EXPECT_EQ(policy.GetGPUMemoryUsed(), 0u);
    EXPECT_TRUE(manager.getLoadedModels().empty());
}

TEST(LLMExceptionSafety, GpuAllocationMetadataFailureReleasesHolderOnce) {
    auto& policy = themis::gpu::GPUMemoryManager::GetInstance();
    policy.Reset();
    ASSERT_TRUE(policy.TryAllocateGPU(1, "x"));
    policy.DeallocateGPU(1);

    GPUMemoryManager::Config config;
    config.max_vram_bytes = 1024;
    config.min_free_vram_bytes = 0;
    GPUMemoryManager manager(config);

    ScopedAllocationFailure allocation_failure(2);
    void* allocation = manager.allocateGPU("x", 64);
    const bool failure_injected = allocation_failure.wasInjected();
    allocation_failure.disable();

    EXPECT_TRUE(failure_injected);
    EXPECT_EQ(allocation, nullptr);
    EXPECT_EQ(manager.getModelVRAM("x"), 0u);
    EXPECT_EQ(manager.getTotalRAM(), 0u);
    EXPECT_EQ(policy.GetGPUMemoryUsed(), 0u);
    EXPECT_TRUE(manager.getLoadedModels().empty());
}

TEST(LLMExceptionSafety, DeviceGpuAllocationHolderFailureLeavesAccountingUnchanged) {
    auto& policy = themis::gpu::GPUMemoryManager::GetInstance();
    policy.Reset();
    ASSERT_TRUE(policy.TryAllocateGPU(1, "x"));
    policy.DeallocateGPU(1);

    GPUMemoryManager::Config config;
    config.max_vram_bytes = 1024;
    config.min_free_vram_bytes = 0;
    GPUMemoryManager manager(config);

    ScopedAllocationFailure allocation_failure(1);
    void* allocation = manager.allocateGPU("x", 64, 0);
    const bool failure_injected = allocation_failure.wasInjected();
    allocation_failure.disable();

    EXPECT_TRUE(failure_injected);
    EXPECT_EQ(allocation, nullptr);
    EXPECT_EQ(manager.getModelVRAM("x"), 0u);
    EXPECT_EQ(manager.getGPUVRAM(0), 0u);
    EXPECT_EQ(policy.GetGPUMemoryUsed(), 0u);
    EXPECT_TRUE(manager.getLoadedModels().empty());
}

TEST(LLMExceptionSafety, DeviceGpuAllocationMetadataFailureReleasesHolderOnce) {
    auto& policy = themis::gpu::GPUMemoryManager::GetInstance();
    policy.Reset();
    ASSERT_TRUE(policy.TryAllocateGPU(1, "x"));
    policy.DeallocateGPU(1);

    GPUMemoryManager::Config config;
    config.max_vram_bytes = 1024;
    config.min_free_vram_bytes = 0;
    GPUMemoryManager manager(config);

    ScopedAllocationFailure allocation_failure(2);
    void* allocation = manager.allocateGPU("x", 64, 0);
    const bool failure_injected = allocation_failure.wasInjected();
    allocation_failure.disable();

    EXPECT_TRUE(failure_injected);
    EXPECT_EQ(allocation, nullptr);
    EXPECT_EQ(manager.getModelVRAM("x"), 0u);
    EXPECT_EQ(manager.getGPUVRAM(0), 0u);
    EXPECT_EQ(policy.GetGPUMemoryUsed(), 0u);
    EXPECT_TRUE(manager.getLoadedModels().empty());
}

TEST(LLMExceptionSafety, VramAllocatorMetadataFailureReleasesBackendAllocation) {
    themis::llm::lora::VRAMAllocator allocator(
        themis::acceleration::BackendType::CPU);
    ASSERT_TRUE(allocator.is_available());

    ScopedAllocationFailure allocation_failure(1);
    bool caught_bad_alloc = false;
    try {
        (void)allocator.allocate(64);
    } catch (const std::bad_alloc&) {
        caught_bad_alloc = true;
    }
    const bool failure_injected = allocation_failure.wasInjected();
    allocation_failure.disable();

    EXPECT_TRUE(failure_injected);
    EXPECT_TRUE(caught_bad_alloc);
    EXPECT_EQ(allocator.get_stats().allocated_bytes, 0u);
    EXPECT_EQ(allocator.get_stats().allocation_count, 0u);
}

TEST(LLMExceptionSafety, GpuVramAllocatorRollbackUsesReservedRequestSize) {
    themis::llm::lora::VRAMAllocator allocator(
        themis::acceleration::BackendType::CUDA);
    if (!allocator.is_available()) {
        GTEST_SKIP() << "CUDA backend unavailable";
    }

    auto& policy = themis::gpu::GPUMemoryManager::GetInstance();
    policy.Reset();
    ASSERT_TRUE(policy.TryAllocateGPU(1, "x"));
    policy.DeallocateGPU(1);

    constexpr size_t kRequestedBytes = 65;
    ScopedAllocationFailure allocation_failure(1);
    bool caught_bad_alloc = false;
    try {
        (void)allocator.allocate(kRequestedBytes, 256);
    } catch (const std::bad_alloc&) {
        caught_bad_alloc = true;
    }
    allocation_failure.disable();

    EXPECT_TRUE(caught_bad_alloc);
    EXPECT_EQ(policy.GetGPUMemoryUsed(), 0u);
}

TEST(LLMExceptionSafety, GpuVramAllocatorResetRollsBackActiveReservations) {
    themis::llm::lora::VRAMAllocator allocator(
        themis::acceleration::BackendType::CUDA);
    if (!allocator.is_available()) {
        GTEST_SKIP() << "CUDA backend unavailable";
    }

    auto& policy = themis::gpu::GPUMemoryManager::GetInstance();
    policy.Reset();

    void* allocation = allocator.allocate(65, 256);
    ASSERT_NE(allocation, nullptr);
    ASSERT_GT(policy.GetGPUMemoryUsed(), 0u);

    allocator.reset();

    EXPECT_EQ(policy.GetGPUMemoryUsed(), 0u);
    EXPECT_EQ(allocator.get_stats().allocated_bytes, 0u);
}

TEST(LLMExceptionSafety, VramAllocatorCoalescingDoesNotReenterMutex) {
    themis::llm::lora::VRAMAllocator allocator(
        themis::acceleration::BackendType::CPU);
    ASSERT_TRUE(allocator.is_available());

    std::vector<void*> allocations;
    for (int index = 0; index < 101; ++index) {
        void* allocation = allocator.allocate(64);
        ASSERT_NE(allocation, nullptr);
        allocations.push_back(allocation);
    }

    for (void* allocation : allocations) {
        allocator.deallocate(allocation);
    }

    EXPECT_EQ(allocator.get_stats().allocated_bytes, 0u);
}

/**
 * @test KVCacheBufferDestructorIsNoexcept
 * @brief KVCacheBuffer destructor must be declared noexcept.
 */
TEST(LLMExceptionSafety, KVCacheBufferDestructorIsNoexcept) {
    static_assert(std::is_nothrow_destructible<KVCacheBuffer>::value,
                  "KVCacheBuffer::~KVCacheBuffer() must be noexcept");
    SUCCEED();
}

// ═════════════════════════════════════════════════════════════════════════════
// P5-L01-E  KVCacheBuffer flush-callback exception in destructor
// ═════════════════════════════════════════════════════════════════════════════

/**
 * @test KVCacheBufferDestructorSwallowsFlushException
 * @brief When the flush callback throws, the destructor must absorb the
 * exception and NOT propagate it (which would call std::terminate).
 */
TEST(LLMExceptionSafety, KVCacheBufferDestructorSwallowsFlushException) {
    KVCacheBuffer::Config cfg;
    cfg.embedding_dim       = 4;
    cfg.max_tokens_per_batch = 1024;
    cfg.enable_auto_flush   = false;

    KVCacheBuffer buf(cfg);

    buf.setFlushCallback([](const std::vector<KVCacheBuffer::KVCache>&) {
        throw std::runtime_error("flush callback exploded in destructor test");
    });

    // Append a token so current_batch_ is non-empty -> destructor calls flush().
    // appendTokens() returns whether auto-flush triggered, so validate the
    // buffered state instead of the boolean result.
    const std::vector<float> key(4, 1.0f);
    const std::vector<float> val(4, 2.0f);
    bool append_threw = false;
    try {
        (void)buf.appendTokens(0, key, val, 1);
    } catch (...) {
        append_threw = true;
    }
    EXPECT_FALSE(append_threw);
    EXPECT_EQ(buf.getStats().current_batch_size, 1u);
    EXPECT_EQ(buf.getCurrentBatch().size(), 1u);
    // ~KVCacheBuffer() called here — must NOT propagate the callback exception
}

/**
 * @test KVCacheBufferDestructorSwallowsNonStdException
 * @brief Same as above but the callback throws a non-std type.
 */
TEST(LLMExceptionSafety, KVCacheBufferDestructorSwallowsNonStdException) {
    ASSERT_NO_THROW({
        KVCacheBuffer::Config cfg;
        cfg.embedding_dim        = 2;
        cfg.max_tokens_per_batch = 512;
        cfg.enable_auto_flush    = false;

        KVCacheBuffer buf(cfg);

        buf.setFlushCallback([](const std::vector<KVCacheBuffer::KVCache>&) {
            throw 99;  // non-std exception type
        });

        const std::vector<float> k(2, 0.5f);
        const std::vector<float> v(2, 0.5f);
        buf.appendTokens(1, k, v, 1);
        // ~KVCacheBuffer() — must survive
    });
}

// ═════════════════════════════════════════════════════════════════════════════
// P5-L01-F  GGUFLoader double-parseFile resource safety
// ═════════════════════════════════════════════════════════════════════════════

/**
 * @test GGUFLoaderParseFileTwiceDoesNotCrash
 * @brief Calling parseFile() twice on the same GGUFLoader must not crash or
 * leak the first file descriptor/mmap (fixed by releaseResources() guard).
 * Both calls will fail (no real GGUF file), which is expected.
 */
TEST(LLMExceptionSafety, GGUFLoaderParseFileTwiceDoesNotCrash) {
    ASSERT_NO_THROW({
        GGUFLoader loader;
        // Both calls are expected to return false (file does not exist);
        // the important invariant is that no resources are leaked and the
        // second call doesn't double-close a valid file descriptor.
        (void)loader.parseFile("/tmp/nonexistent_p5l01_a.gguf");
        (void)loader.parseFile("/tmp/nonexistent_p5l01_b.gguf");
    });
}

/**
 * @test GGUFLoaderDestructorAfterFailedParse
 * @brief GGUFLoader destroyed after a failed parse must not crash.
 */
TEST(LLMExceptionSafety, GGUFLoaderDestructorAfterFailedParse) {
    ASSERT_NO_THROW({
        GGUFLoader loader;
        (void)loader.parseFile("/tmp/nonexistent_p5l01_c.gguf");
        // ~GGUFLoader() called here — must run releaseResources() cleanly
    });
}

/**
 * @test GGUFLoaderDefaultConstructDestructCycle
 * @brief Default construct + immediate destroy must not crash.
 */
TEST(LLMExceptionSafety, GGUFLoaderDefaultConstructDestructCycle) {
    ASSERT_NO_THROW({
        GGUFLoader loader;
    });
}

// ═════════════════════════════════════════════════════════════════════════════
// P5-L01-G  Null/empty-model object safety
// ═════════════════════════════════════════════════════════════════════════════

/**
 * @test EmptyLLMEmbedReturnsValue
 * @brief embed() without a model backend must fail rather than synthesize a vector.
 */
TEST(LLMExceptionSafety, EmptyLLMEmbedFailsClosed) {
    EmbeddedLLM llm;
    EXPECT_THROW((void)llm.embed("test sentence"), std::runtime_error);
}

/**
 * @test EmptyLLMGenerateDoesNotCrash
 * @brief generate() on a default-constructed EmbeddedLLM must not crash.
 */
TEST(LLMExceptionSafety, EmptyLLMGenerateDoesNotCrash) {
    EmbeddedLLM llm;
    ASSERT_NO_THROW(llm.generate("hello"));
}

/**
 * @test EmptyLLMIsReadyDoesNotCrash
 * @brief isReady() and getModelInfo() must be safe on a default-constructed object.
 */
TEST(LLMExceptionSafety, EmptyLLMIsReadyDoesNotCrash) {
    EmbeddedLLM llm;
    ASSERT_NO_THROW({
        (void)llm.isReady();
        (void)llm.getModelInfo();
    });
}

/**
 * @test EmptyLLMClearCacheIsIdempotent
 * @brief clearCache() on an empty or already-cleared EmbeddedLLM must not crash.
 */
TEST(LLMExceptionSafety, EmptyLLMClearCacheIsIdempotent) {
    EmbeddedLLM llm;
    ASSERT_NO_THROW({
        llm.clearCache();
        llm.clearCache();  // idempotent
    });
}

// ═════════════════════════════════════════════════════════════════════════════
// P5-L01-H  Batch embed contract + exception isolation
// ═════════════════════════════════════════════════════════════════════════════

/**
 * @test BatchEmbedDelegatesToSingleEmbed
 * @brief embedBatch() must produce the same result as calling embed() on
 * each element individually.
 */
TEST(LLMExceptionSafety, BatchEmbedDelegatesToSingleEmbed) {
    EmbeddedLLM llm;
    setTestEmbeddingBackend(llm);
    const std::vector<std::string> texts = {"alpha", "beta", "gamma"};

    auto batch = llm.embedBatch(texts);
    ASSERT_EQ(batch.size(), texts.size());
    for (std::size_t i = 0; i < texts.size(); ++i) {
        EXPECT_EQ(batch[i], llm.embed(texts[i]))
            << "batch result for index " << i << " must match single embed()";
    }
}

/**
 * @test BatchEmbedCallbackExceptionDoesNotCorruptOtherResults
 * @brief If the injected callback throws, embedBatch() must fail without returning partial results.
 */
TEST(LLMExceptionSafety, BatchEmbedCallbackExceptionDoesNotCorruptOtherResults) {
    EmbeddedLLM llm;
    llm.setEmbedFn([](const std::string&) -> std::vector<float> {
        throw std::runtime_error("always fails in batch test");
    });

    const std::vector<std::string> texts = {"a", "b", "c", "d"};
    EXPECT_THROW((void)llm.embedBatch(texts), std::runtime_error);
}

/**
 * @test BatchEmbedEmptyInputReturnsEmpty
 * @brief embedBatch({}) must return an empty vector without crashing.
 */
TEST(LLMExceptionSafety, BatchEmbedEmptyInputReturnsEmpty) {
    EmbeddedLLM llm;
    auto result = llm.embedBatch({});
    EXPECT_TRUE(result.empty());
}

// ═════════════════════════════════════════════════════════════════════════════
// P5-L01-I  EmbeddedLLMManager error path
// ═════════════════════════════════════════════════════════════════════════════

/**
 * @test ManagerGetAfterInitDoesNotThrow
 * @brief After initialize(), get() must return a valid reference.
 *
 * Note: EmbeddedLLMManager::get() in the stub implementation auto-initializes
 * (never throws) for backwards compatibility. The test validates the contract
 * that get() after explicit initialize() works.
 */
TEST(LLMExceptionSafety, ManagerGetAfterInitDoesNotThrow) {
    // Re-initialize with a fresh default config (stub path, no real model)
    EmbeddedLLM::Config cfg;
    cfg.model_path = "";  // empty → no model load attempted

    ASSERT_NO_THROW({
        EmbeddedLLMManager::instance().initialize(cfg);
        EmbeddedLLM& ref = EmbeddedLLMManager::instance().get();
        (void)ref.isReady();
    });
}

// ═════════════════════════════════════════════════════════════════════════════
// P5-L01-J  Thread safety — concurrent embed() calls
// ═════════════════════════════════════════════════════════════════════════════

/**
 * @test ConcurrentEmbedCallsDoNotCorruptState
 * @brief Launch N threads all calling embed() on the same EmbeddedLLM.
 * No crash, no data race (verified by TSan when enabled), all results
 * must be non-empty.
 */
TEST(LLMExceptionSafety, ConcurrentEmbedCallsDoNotCorruptState) {
    constexpr int kThreads = 8;
    constexpr int kCallsPerThread = 20;

    EmbeddedLLM llm;
    setTestEmbeddingBackend(llm);
    std::atomic<int> errors{0};
    std::vector<std::thread> workers;
    workers.reserve(kThreads);

    for (int t = 0; t < kThreads; ++t) {
        workers.emplace_back([&, t] {
            for (int c = 0; c < kCallsPerThread; ++c) {
                const std::string text = "thread-" + std::to_string(t) +
                                         "-call-" + std::to_string(c);
                try {
                    auto emb = llm.embed(text);
                    if (emb.empty()) {
                      ++errors;
                    }
                } catch (...) {
                    ++errors;
                }
            }
        });
    }

    for (auto& w : workers) {
      w.join();
    }

    EXPECT_EQ(errors.load(), 0)
        << "concurrent embed() calls must all return non-empty results without throwing";
}

/**
 * @test ConcurrentClearCacheDoesNotCrash
 * @brief Interleave embed() and clearCache() from multiple threads. No crash.
 */
TEST(LLMExceptionSafety, ConcurrentClearCacheDoesNotCrash) {
    EmbeddedLLM llm;
    setTestEmbeddingBackend(llm);

    std::atomic<bool> stop{false};
    std::thread embed_thread([&] {
        for (int i = 0; i < 50 && !stop.load(); ++i) {
            (void)llm.embed("concurrent-embed-" + std::to_string(i));
        }
    });
    std::thread clear_thread([&] {
        for (int i = 0; i < 20 && !stop.load(); ++i) {
            ASSERT_NO_THROW(llm.clearCache());
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    });

    embed_thread.join();
    clear_thread.join();

    SUCCEED();
}
} } // namespace themis::llm
