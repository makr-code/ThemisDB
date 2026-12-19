// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

/// @file bench_hardware_baseline.cpp
/// @brief Hardware-only baselines for normalizing ThemisDB benchmark results.
///
/// Host-memory workloads reuse the established measurement patterns in
/// benchmarks/base/bench_auto_buffers.cpp. Vulkan transfers reuse the published
/// ThemisDB VulkanContext/VulkanBuffer path used by
/// benchmarks/gpu/bench_vulkan_lora.cpp; no benchmark-only Vulkan stub is used.

#include <benchmark/benchmark.h>

#include <algorithm>
#include <atomic>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <Windows.h>
#include <winioctl.h>
#endif

#ifdef THEMIS_HARDWARE_BASELINE_VULKAN
#include "llm/lora_framework/vulkan_buffer.h"
#include "llm/lora_framework/vulkan_context.h"
#endif

namespace {

constexpr std::size_t kOneMiB = 1024 * 1024;
constexpr std::size_t kRamBufferSize = 128 * kOneMiB;
constexpr std::size_t kStorageFileSize = 64 * kOneMiB;
constexpr std::size_t kStorageIoSize = 1024 * 1024;

std::filesystem::path environmentPath(const char* name) {
    const char* value = std::getenv(name);
    return value == nullptr ? std::filesystem::path{} : std::filesystem::path(value);
}

std::filesystem::path hardwareStoragePath(int selector) {
    if (selector == 1) {
        return environmentPath("THEMIS_HW_NVME_PATH");
    }
    if (selector == 2) {
        return environmentPath("THEMIS_HW_SATA_PATH");
    }
    return std::filesystem::temp_directory_path();
}

#ifdef _WIN32
std::string storageBusName(const std::filesystem::path& path) {
    std::filesystem::path absolute = std::filesystem::absolute(path);
    const std::wstring root = absolute.root_name().wstring();
    if (root.size() < 2 || root[1] != L':') {
        return "unknown";
    }

    const std::wstring device_path = L"\\\\.\\" + root;
    HANDLE device = CreateFileW(
        device_path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
        OPEN_EXISTING, 0, nullptr);
    if (device == INVALID_HANDLE_VALUE) {
        return "unknown";
    }

    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceProperty;
    query.QueryType = PropertyStandardQuery;
    alignas(STORAGE_DEVICE_DESCRIPTOR) std::array<std::uint8_t, 4096> buffer{};
    DWORD bytes = 0;
    const BOOL ok = DeviceIoControl(
        device, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query),
        buffer.data(), static_cast<DWORD>(buffer.size()), &bytes, nullptr);
    CloseHandle(device);
    if (!ok) {
        return "unknown";
    }

    auto* descriptor = reinterpret_cast<STORAGE_DEVICE_DESCRIPTOR*>(buffer.data());
    switch (descriptor->BusType) {
        case BusTypeSata: return "SATA";
        case BusTypeNvme: return "NVMe";
        case BusTypeRAID: return "RAID";
        case BusTypeUsb: return "USB";
        case BusTypeSas: return "SAS";
        case BusTypeAta: return "ATA";
        default: return "bus-" + std::to_string(static_cast<int>(descriptor->BusType));
    }
}
#else
std::string storageBusName(const std::filesystem::path&) {
    return "unknown";
}
#endif

void BM_CpuScalar(benchmark::State& state) {
    std::uint64_t value = 0xcbf29ce484222325ULL;
    constexpr std::size_t kOperationsPerIteration = 65536;
    for (auto _ : state) {
        for (std::size_t i = 0; i < kOperationsPerIteration; ++i) {
            value ^= static_cast<std::uint64_t>(i) + value;
            value *= 0x100000001b3ULL;
        }
        benchmark::DoNotOptimize(value);
    }
    state.SetItemsProcessed(state.iterations() * kOperationsPerIteration);
}
BENCHMARK(BM_CpuScalar)->Unit(benchmark::kNanosecond)->UseRealTime();

void BM_CpuParallel(benchmark::State& state) {
    const std::size_t worker_count =
        std::max<std::size_t>(1, std::thread::hardware_concurrency());
    std::atomic<std::uint64_t> checksum{0};
    constexpr std::size_t kOperationsPerWorker = 65536;

    for (auto _ : state) {
        std::vector<std::thread> workers;
        workers.reserve(worker_count);
        for (std::size_t worker = 0; worker < worker_count; ++worker) {
            workers.emplace_back([worker, &checksum]() {
                std::uint64_t value = 0x9e3779b97f4a7c15ULL + worker;
                for (std::size_t i = 0; i < kOperationsPerWorker; ++i) {
                    value ^= value >> 12;
                    value *= 0xff51afd7ed558ccdULL;
                    value ^= value >> 9;
                }
                checksum.fetch_add(value, std::memory_order_relaxed);
            });
        }
        for (auto& worker : workers) {
            worker.join();
        }
        benchmark::DoNotOptimize(checksum.load(std::memory_order_relaxed));
    }
    state.counters["workers"] = static_cast<double>(worker_count);
    state.SetItemsProcessed(
        state.iterations() * worker_count * kOperationsPerWorker);
}
BENCHMARK(BM_CpuParallel)->Threads(1)->Unit(benchmark::kMicrosecond)->UseRealTime();

void BM_RamSequentialRead(benchmark::State& state) {
    std::vector<std::uint64_t> values(kRamBufferSize / sizeof(std::uint64_t), 1);
    std::uint64_t checksum = 0;
    for (auto _ : state) {
        for (std::uint64_t value : values) {
            checksum += value;
        }
        benchmark::DoNotOptimize(checksum);
    }
    state.SetBytesProcessed(state.iterations() * kRamBufferSize);
}
BENCHMARK(BM_RamSequentialRead)->Unit(benchmark::kMillisecond)->UseRealTime();

void BM_RamSequentialWrite(benchmark::State& state) {
    std::vector<std::byte> values(kRamBufferSize);
    for (auto _ : state) {
        std::memset(values.data(), 0x5a, values.size());
        benchmark::ClobberMemory();
    }
    state.SetBytesProcessed(state.iterations() * kRamBufferSize);
}
BENCHMARK(BM_RamSequentialWrite)->Unit(benchmark::kMillisecond)->UseRealTime();

void BM_RamCopy(benchmark::State& state) {
    std::vector<std::byte> source(kRamBufferSize, std::byte{0x5a});
    std::vector<std::byte> destination(kRamBufferSize);
    for (auto _ : state) {
        std::memcpy(destination.data(), source.data(), source.size());
        benchmark::ClobberMemory();
    }
    state.SetBytesProcessed(state.iterations() * kRamBufferSize * 2);
}
BENCHMARK(BM_RamCopy)->Unit(benchmark::kMillisecond)->UseRealTime();

void BM_RamRandomAccessLatency(benchmark::State& state) {
    constexpr std::size_t kOperations = 1 << 16;
    constexpr std::size_t kWords = kRamBufferSize / sizeof(std::uint64_t);
    std::vector<std::uint64_t> chain(kWords);
    for (std::size_t i = 0; i < kWords; ++i) {
        chain[i] = (i * 0x9e3779b1U) % kWords;
    }

    std::size_t index = 0;
    for (auto _ : state) {
        for (std::size_t i = 0; i < kOperations; ++i) {
            index = static_cast<std::size_t>(chain[index]);
        }
        benchmark::DoNotOptimize(index);
    }
    state.SetItemsProcessed(state.iterations() * kOperations);
}
BENCHMARK(BM_RamRandomAccessLatency)->Unit(benchmark::kNanosecond)->UseRealTime();

#ifdef _WIN32
std::filesystem::path uniqueStorageFile(const std::filesystem::path& directory) {
    const auto suffix = std::to_string(
        static_cast<std::uint64_t>(std::chrono::steady_clock::now()
                                       .time_since_epoch().count()));
    return directory / ("themis-hardware-baseline-" + suffix + ".bin");
}

bool isDistinctStorageVolume(
    int selector,
    const std::filesystem::path& directory) {
    if (selector == 0) {
        return true;
    }
    std::error_code error;
    const auto candidate =
        std::filesystem::weakly_canonical(
            std::filesystem::absolute(directory, error), error);
    const auto default_volume =
        std::filesystem::weakly_canonical(
            std::filesystem::absolute(
                std::filesystem::temp_directory_path(), error),
            error);
    if (error) {
        return false;
    }
    return candidate.root_name() != default_volume.root_name();
}

void BM_StorageSequentialReadWrite(benchmark::State& state) {
    const auto directory = hardwareStoragePath(static_cast<int>(state.range(0)));
    if (directory.empty()) {
        state.SkipWithMessage("Set THEMIS_HW_NVME_PATH or THEMIS_HW_SATA_PATH");
        return;
    }
    if (!isDistinctStorageVolume(
            static_cast<int>(state.range(0)), directory)) {
        state.SkipWithMessage(
            "Configured hardware path shares the default temporary volume; "
            "independent storage baseline requires a distinct volume");
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    if (ec) {
        state.SkipWithError("Hardware storage path is unavailable");
        return;
    }

    void* aligned = VirtualAlloc(
        nullptr, kStorageIoSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (aligned == nullptr) {
        state.SkipWithError("Unable to allocate aligned storage buffer");
        return;
    }
    std::memset(aligned, 0x5a, kStorageIoSize);
    const auto file_path = uniqueStorageFile(directory);
    const std::wstring file_name = file_path.wstring();
    HANDLE file = CreateFileW(
        file_name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
        CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_NO_BUFFERING |
                           FILE_FLAG_WRITE_THROUGH,
        nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        VirtualFree(aligned, 0, MEM_RELEASE);
        state.SkipWithError("Unable to open unbuffered storage benchmark file");
        return;
    }

    std::uint64_t bytes = 0;
    bool io_failed = false;
    DWORD transferred = 0;
    for (auto _ : state) {
        SetFilePointer(file, 0, nullptr, FILE_BEGIN);
        for (std::size_t offset = 0; offset < kStorageFileSize; offset += kStorageIoSize) {
            if (!WriteFile(file, aligned, static_cast<DWORD>(kStorageIoSize),
                           &transferred, nullptr) ||
                transferred != kStorageIoSize) {
                state.SkipWithError("Unbuffered storage write failed");
                io_failed = true;
                break;
            }
            bytes += transferred;
        }
        if (io_failed) {
            break;
        }
        SetFilePointer(file, 0, nullptr, FILE_BEGIN);
        for (std::size_t offset = 0; offset < kStorageFileSize; offset += kStorageIoSize) {
            if (!ReadFile(file, aligned, static_cast<DWORD>(kStorageIoSize),
                          &transferred, nullptr) ||
                transferred != kStorageIoSize) {
                state.SkipWithError("Unbuffered storage read failed");
                io_failed = true;
                break;
            }
            bytes += transferred;
        }
        benchmark::DoNotOptimize(*static_cast<std::byte*>(aligned));
    }

    CloseHandle(file);
    VirtualFree(aligned, 0, MEM_RELEASE);
    DeleteFileW(file_name.c_str());
    state.SetLabel(storageBusName(directory) + ":" + directory.root_name().string());
    state.SetBytesProcessed(bytes);
}
BENCHMARK(BM_StorageSequentialReadWrite)
    ->Args({0})
    ->Args({1})
    ->Args({2})
    ->Unit(benchmark::kMillisecond)
    ->UseRealTime();
#endif

#ifdef THEMIS_HARDWARE_BASELINE_VULKAN

using themis::lora::vulkan::VulkanBuffer;
using themis::lora::vulkan::VulkanContext;

std::uint64_t deviceLocalMemoryBytes(
    const VkPhysicalDeviceMemoryProperties& properties) {
    std::uint64_t total = 0;
    for (std::uint32_t i = 0; i < properties.memoryHeapCount; ++i) {
        if ((properties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) {
            total += properties.memoryHeaps[i].size;
        }
    }
    return total;
}

void BM_VulkanDeviceMemoryBandwidth(benchmark::State& state) {
    VulkanContext context;
    if (!context.initialize(0, false)) {
        state.SkipWithMessage("Vulkan transfer device unavailable");
        return;
    }
    constexpr VkDeviceSize size = 32 * 1024 * 1024;
    try {
        VulkanBuffer first(&context, size, VulkanBuffer::Usage::DeviceLocal);
        VulkanBuffer second(&context, size, VulkanBuffer::Usage::DeviceLocal);
        for (auto _ : state) {
            second.copy_from(first, size);
        }
        state.counters["vram_bytes"] = static_cast<double>(
            deviceLocalMemoryBytes(context.memory_properties()));
        state.SetLabel(
            std::string("Vulkan VRAM:") +
            context.device_properties().deviceName);
        state.SetBytesProcessed(
            state.iterations() * static_cast<std::uint64_t>(size));
    } catch (const std::exception& error) {
        state.SkipWithMessage("Insufficient Vulkan device-local memory");
        state.SetLabel(error.what());
    }
}
BENCHMARK(BM_VulkanDeviceMemoryBandwidth)
    ->Unit(benchmark::kMillisecond)
    ->UseRealTime();

void BM_VulkanHostDeviceTransfer(benchmark::State& state) {
    VulkanContext context;
    if (!context.initialize(0, false)) {
        state.SkipWithMessage("Vulkan transfer device unavailable");
        return;
    }
    constexpr VkDeviceSize size = 32 * 1024 * 1024;
    std::vector<std::uint8_t> source(static_cast<std::size_t>(size), 0x5a);
    std::vector<std::uint8_t> destination(static_cast<std::size_t>(size));
    try {
        VulkanBuffer device(&context, size, VulkanBuffer::Usage::DeviceLocal);
        for (auto _ : state) {
            device.upload(source.data(), size);
            device.download(destination.data(), size);
            benchmark::DoNotOptimize(destination.front());
        }
        state.SetLabel(
            std::string("PCIe/Vulkan proxy:") +
            context.device_properties().deviceName);
        state.SetBytesProcessed(
            state.iterations() * static_cast<std::uint64_t>(size) * 2);
    } catch (const std::exception& error) {
        state.SkipWithMessage("Insufficient Vulkan transfer memory");
        state.SetLabel(error.what());
    }
}
BENCHMARK(BM_VulkanHostDeviceTransfer)
    ->Unit(benchmark::kMillisecond)
    ->UseRealTime();

#else
void BM_VulkanUnavailable(benchmark::State& state) {
    state.SkipWithMessage("Vulkan SDK was not available when this benchmark was built");
}
BENCHMARK(BM_VulkanUnavailable);
#endif

}  // namespace

BENCHMARK_MAIN();
