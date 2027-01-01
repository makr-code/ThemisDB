/**
 * @file inference_placement_planner.cpp
 * @brief Exact no-allocation placement over the pinned llama.cpp implementation.
 */

#include "llm/inference_placement_planner.h"

#include "ggml.h"
#include "ggml-backend.h"
#include "gguf.h"
#include "llama.h"
#include "../../llama.cpp/src/llama-ext.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <memory>
#include <mutex>
#include <numeric>
#include <sstream>
#include <unordered_map>
#include <utility>

#include <openssl/evp.h>

namespace themis::llm {
namespace {

using json = nlohmann::json;

std::mutex llama_measurement_mutex;

struct ContextLogState {
    std::string pending;
    bool flash_attention_forced_off = false;
    ggml_log_callback passthrough = nullptr;
    void* passthrough_user_data = nullptr;
};

void contextLogCallback(
    ggml_log_level level, const char* text, void* user_data) {
    auto& state = *static_cast<ContextLogState*>(user_data);
    if (state.passthrough && state.passthrough != contextLogCallback) {
        state.passthrough(level, text, state.passthrough_user_data);
    }
    if (!text) return;
    state.pending.append(text);
    for (std::size_t newline = state.pending.find('\n');
         newline != std::string::npos;
         newline = state.pending.find('\n')) {
        const auto line = state.pending.substr(0, newline);
        state.pending.erase(0, newline + 1);
        if (line.find("flash_attn is not compatible") != std::string::npos ||
            line.find("forcing off") != std::string::npos) {
            state.flash_attention_forced_off = true;
        }
    }
}

class ScopedContextLogCapture {
public:
    ScopedContextLogCapture() {
        llama_log_get(&previous_, &previous_user_data_);
        state_.passthrough = previous_;
        state_.passthrough_user_data = previous_user_data_;
        llama_log_set(contextLogCallback, &state_);
    }
    ~ScopedContextLogCapture() noexcept {
        llama_log_set(previous_, previous_user_data_);
    }
    [[nodiscard]] bool flashAttentionForcedOff() const noexcept {
        return state_.flash_attention_forced_off;
    }

private:
    ggml_log_callback previous_ = nullptr;
    void* previous_user_data_ = nullptr;
    ContextLogState state_;
};

[[noreturn]] void fail(InferencePlacementErrorCode code, std::string reason) {
    throw InferencePlacementError(code, std::move(reason));
}

std::uint64_t checkedAdd(std::uint64_t a, std::uint64_t b) {
    if (b > std::numeric_limits<std::uint64_t>::max() - a) {
        fail(InferencePlacementErrorCode::ArithmeticOverflow, "byte total overflow");
    }
    return a + b;
}

std::string sha256File(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        fail(InferencePlacementErrorCode::ArtifactIoFailure,
             "cannot open GGUF artifact '" + path.string() + "'");
    }
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(
        EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!context || EVP_DigestInit_ex(context.get(), EVP_sha256(), nullptr) != 1) {
        fail(InferencePlacementErrorCode::ArtifactIoFailure,
             "cannot initialize artifact SHA-256");
    }
    std::array<char, 1024 * 64> buffer{};
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const auto count = input.gcount();
        if (count > 0 &&
            EVP_DigestUpdate(context.get(), buffer.data(),
                             static_cast<std::size_t>(count)) != 1) {
            fail(InferencePlacementErrorCode::ArtifactIoFailure,
                 "cannot update artifact SHA-256");
        }
    }
    if (!input.eof()) {
        fail(InferencePlacementErrorCode::ArtifactIoFailure,
             "cannot read complete GGUF artifact '" + path.string() + "'");
    }
    std::array<unsigned char, EVP_MAX_MD_SIZE> bytes{};
    unsigned int size = 0;
    if (EVP_DigestFinal_ex(context.get(), bytes.data(), &size) != 1 || size != 32) {
        fail(InferencePlacementErrorCode::ArtifactIoFailure,
             "cannot finalize artifact SHA-256");
    }
    std::ostringstream output;
    output << std::hex << std::setfill('0');
    for (unsigned int i = 0; i < size; ++i) {
        output << std::setw(2) << static_cast<unsigned int>(bytes[i]);
    }
    return output.str();
}

std::string sha256Text(const std::string& value) {
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(
        EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!context || EVP_DigestInit_ex(context.get(), EVP_sha256(), nullptr) != 1 ||
        EVP_DigestUpdate(context.get(), value.data(), value.size()) != 1) {
        fail(InferencePlacementErrorCode::ArtifactIoFailure,
             "cannot initialize placement digest");
    }
    std::array<unsigned char, EVP_MAX_MD_SIZE> bytes{};
    unsigned int size = 0;
    if (EVP_DigestFinal_ex(context.get(), bytes.data(), &size) != 1 || size != 32) {
        fail(InferencePlacementErrorCode::ArtifactIoFailure,
             "cannot finalize placement digest");
    }
    std::ostringstream output;
    output << std::hex << std::setfill('0');
    for (unsigned int i = 0; i < size; ++i) {
        output << std::setw(2) << static_cast<unsigned int>(bytes[i]);
    }
    return output.str();
}

bool validDigest(std::string value) {
    if (value.size() != 64) return false;
    return std::all_of(value.begin(), value.end(), [](unsigned char c) {
        return std::isdigit(c) || (c >= 'a' && c <= 'f');
    });
}

struct GgufInventory {
    std::uint64_t file_bytes = 0;
    std::uint64_t tensor_bytes = 0;
};

GgufInventory inspectGguf(const std::filesystem::path& path) {
    std::error_code error;
    const auto file_size = std::filesystem::file_size(path, error);
    if (error) {
        fail(InferencePlacementErrorCode::ArtifactIoFailure,
             "cannot stat GGUF artifact '" + path.string() + "': " + error.message());
    }
    gguf_init_params parameters{};
    parameters.no_alloc = true;
    std::unique_ptr<gguf_context, decltype(&gguf_free)> gguf(
        gguf_init_from_file(path.string().c_str(), parameters), gguf_free);
    if (!gguf) {
        fail(InferencePlacementErrorCode::LlamaMetadataFailure,
             "pinned GGUF parser rejected artifact '" + path.string() + "'");
    }
    GgufInventory result;
    result.file_bytes = static_cast<std::uint64_t>(file_size);
    const std::int64_t tensors = gguf_get_n_tensors(gguf.get());
    if (tensors < 0) {
        fail(InferencePlacementErrorCode::LlamaMetadataFailure,
             "GGUF tensor inventory is invalid");
    }
    for (std::int64_t index = 0; index < tensors; ++index) {
        result.tensor_bytes =
            checkedAdd(result.tensor_bytes, gguf_get_tensor_size(gguf.get(), index));
    }
    return result;
}

ggml_type kvType(const std::string& value) {
    if (value == "f16") return GGML_TYPE_F16;
    if (value == "bf16") return GGML_TYPE_BF16;
    if (value == "q8_0") return GGML_TYPE_Q8_0;
    fail(InferencePlacementErrorCode::InvalidRequest,
         "unsupported KV precision '" + value + "'");
}

std::uint32_t selectedContext(const InferencePlacementRequest& request) {
    std::uint64_t context = request.context_tokens;
    if (request.placement_profile == InferencePlacementProfile::ReducedContext) {
        if (request.reduced_context_tokens == 0 ||
            request.reduced_context_tokens >= request.context_tokens) {
            fail(InferencePlacementErrorCode::InvalidRequest,
                 "ReducedContext requires a non-zero context below the requested context");
        }
        context = request.reduced_context_tokens;
    }
    const auto total = checkedAdd(context, request.output_tokens);
    constexpr std::uint64_t alignment = 256;
    if (total > std::numeric_limits<std::uint32_t>::max() - (alignment - 1)) {
        fail(InferencePlacementErrorCode::ArithmeticOverflow,
             "aligned context and output token total exceeds llama.cpp uint32 range");
    }
    return static_cast<std::uint32_t>(
        ((total + alignment - 1) / alignment) * alignment);
}

std::unordered_map<std::string, std::uint64_t> capacityByDevice(
    const ModelHostInventory& host) {
    std::unordered_map<std::string, std::uint64_t> capacities;
    for (const auto& device : host.device_capacity) {
        if (!capacities.emplace(device.name, device.available_vram_bytes).second) {
            fail(InferencePlacementErrorCode::InvalidRequest,
                 "duplicate host device '" + device.name + "'");
        }
    }
    return capacities;
}

bool equalBackend(std::string left, std::string right) {
    const auto lower = [](char value) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(value)));
    };
    std::transform(left.begin(), left.end(), left.begin(), lower);
    std::transform(right.begin(), right.end(), right.begin(), lower);
    return left == right;
}

std::string normalizeQuantization(std::string value) {
    constexpr std::string_view guessed = "(guessed) ";
    if (value.starts_with(guessed)) value.erase(0, guessed.size());
    if (value == "all F32") return "F32";
    if (const auto separator = value.find(" - "); separator != std::string::npos) {
        const auto base = value.substr(0, separator);
        const auto qualifier = value.substr(separator + 3);
        if (base == "Q3_K" || base == "Q4_K" || base == "Q5_K") {
            if (qualifier == "Small") return base + "_S";
            if (qualifier == "Medium") return base + "_M";
            if (qualifier == "Large") return base + "_L";
        }
        value.erase(separator);
    }
    return value;
}

std::vector<float> tensorSplit(const InferencePlacementRequest& request);

std::vector<ggml_backend_dev_t> resolveDevices(
    const InferencePlacementRequest& request) {
    ggml_backend_load_all();
    std::vector<ggml_backend_dev_t> result;
    for (const auto& requested : request.devices) {
        ggml_backend_dev_t found = nullptr;
        for (std::size_t i = 0; i < ggml_backend_dev_count(); ++i) {
            auto* device = ggml_backend_dev_get(i);
            if (device && std::string(ggml_backend_dev_name(device)) == requested.device) {
                const auto* backend =
                    ggml_backend_reg_name(ggml_backend_dev_backend_reg(device));
                if (!backend || !equalBackend(backend, requested.backend)) {
                    fail(InferencePlacementErrorCode::BackendUnavailable,
                         "requested accelerator '" + requested.device +
                             "' is present on a different backend");
                }
                found = device;
                break;
            }
        }
        if (!found) {
            fail(InferencePlacementErrorCode::BackendUnavailable,
                 "requested accelerator '" + requested.device +
                     "' is unavailable in the current backend inventory");
        }
        result.push_back(found);
    }
    result.push_back(nullptr);
    return result;
}

enum class AdapterRowKind { Device, Host };

struct AdapterRow {
    AdapterRowKind kind = AdapterRowKind::Device;
    std::string name;
    std::uint64_t model = 0;
    std::uint64_t context = 0;
    std::uint64_t compute = 0;
};

struct AdapterMeasurement {
    std::vector<AdapterRow> rows;
    std::uint32_t train_context = 0;
    std::uint32_t actual_context = 0;
    std::int32_t model_layers = 0;
    std::string quantization;
    bool projected_context = false;
};

AdapterMeasurement measure(const InferencePlacementRequest& request,
                           std::uint32_t n_ctx,
                           std::int32_t n_gpu_layers,
                           bool offload_kqv) {
    std::vector<ggml_backend_dev_t> selected_devices;
    if (n_gpu_layers != 0) {
        selected_devices = resolveDevices(request);
    }
    auto split = tensorSplit(request);

    auto model_params = llama_model_default_params();
    model_params.n_gpu_layers = n_gpu_layers;
    model_params.split_mode = LLAMA_SPLIT_MODE_LAYER;
    model_params.load_mtp = request.draft_strategy == "native-multi-token";
    // no_alloc already makes resident file mapping indeterminate: model
    // tensors are measured by byte requirement, while mmap/mlock residency is
    // accounted explicitly in the resulting plan. Using mmap during the
    // no_alloc probe can route CPU tensors through a GPU host-buffer type and
    // trigger llama.cpp's no_alloc assertion. Measure allocation from the
    // ordinary in-memory tensor mapping, then preserve the requested load mode
    // in InferenceLlamaParameters for the one real load.
    model_params.load_mode = LLAMA_LOAD_MODE_NONE;
    model_params.devices = selected_devices.empty() ? nullptr : selected_devices.data();
    model_params.tensor_split = split.empty() ? nullptr : split.data();
    model_params.no_alloc = true;

    auto context_params = llama_context_default_params();
    context_params.n_ctx = n_ctx;
    context_params.n_batch = request.batch_size;
    context_params.n_ubatch = request.batch_size;
    context_params.n_seq_max = request.sequence_count;
    context_params.type_k = kvType(request.kv_cache_precision);
    context_params.type_v = kvType(request.kv_cache_precision);
    context_params.offload_kqv = offload_kqv;
    context_params.moe_cache_size =
        static_cast<std::size_t>(request.moe_cache_size_bytes);
    context_params.moe_cache_cpu_share = request.moe_cache_cpu_share;
    if (request.attention == "flash") {
        context_params.flash_attn_type = LLAMA_FLASH_ATTN_TYPE_ENABLED;
    } else if (request.attention == "full" || request.attention.empty()) {
        context_params.flash_attn_type = LLAMA_FLASH_ATTN_TYPE_DISABLED;
    } else {
        fail(InferencePlacementErrorCode::InvalidRequest,
             "unsupported exact llama.cpp attention mode '" + request.attention + "'");
    }

    AdapterMeasurement result;
    std::unique_ptr<llama_model, decltype(&llama_model_free)> model(
        nullptr, llama_model_free);
    std::unique_ptr<llama_context, decltype(&llama_free)> context(nullptr, llama_free);
    try {
        std::lock_guard<std::mutex> guard(llama_measurement_mutex);
        model.reset(llama_model_load_from_file(
            request.gguf_path.string().c_str(), model_params));
        if (!model) throw std::runtime_error("llama_model_load_from_file failed");
        const auto model_layers = llama_model_n_layer(model.get());
        if (model_layers < 0 ||
            n_gpu_layers > model_layers) {
            fail(InferencePlacementErrorCode::InvalidRequest,
                 "requested GPU layers exceed the GGUF model layer bound");
        }
        if (model_params.load_mtp &&
            llama_model_n_layer_nextn(model.get()) <= 0) {
            fail(InferencePlacementErrorCode::UnsupportedCapability,
                 "the loaded model does not declare native MTP layers");
        }
        ScopedContextLogCapture context_logs;
        context.reset(llama_init_from_model(model.get(), context_params));
        if (!context) throw std::runtime_error("llama_init_from_model failed");
        if (context_params.flash_attn_type == LLAMA_FLASH_ATTN_TYPE_ENABLED &&
            context_logs.flashAttentionForcedOff()) {
            fail(InferencePlacementErrorCode::UnsupportedCapability,
                 "llama.cpp forced off the explicitly requested Flash Attention mode");
        }
        // Flash Attention requires a materialized graph so llama.cpp can report
        // an unsupported backend/model combination. Full attention needs no
        // speculative graph reservation: llama_init_from_model() plus the exact
        // memory breakdown already measures its context and compute residency.
        // Reserving a full 256K graph can exhaust ggml's 16 MiB object pool even
        // though the actual context allocation is host-resident and feasible.
        if (context_params.flash_attn_type ==
                LLAMA_FLASH_ATTN_TYPE_ENABLED &&
            !llama_graph_reserve(context.get(), 1, 1, 1)) {
            fail(InferencePlacementErrorCode::UnsupportedCapability,
                 "llama.cpp could not reserve the explicitly requested context graph");
        }
        if (request.moe_cache_size_bytes != 0 &&
            llama_model_n_expert(model.get()) <= 0) {
            fail(InferencePlacementErrorCode::UnsupportedCapability,
                 "MoE cache controls were requested for a non-MoE model");
        }
        result.train_context = llama_model_n_ctx_train(model.get());
        result.actual_context = llama_n_ctx(context.get());
        result.model_layers = model_layers;
        const auto* quantization = llama_ftype_name(llama_model_ftype(model.get()));
        if (!quantization) {
            throw std::runtime_error("llama.cpp did not identify GGUF file type");
        }
        result.quantization = normalizeQuantization(quantization);

        const auto device_count = llama_model_n_devices(model.get());
        std::vector<AdapterRow> rows(static_cast<std::size_t>(
            std::max<std::int32_t>(0, device_count)));
        for (std::int32_t index = 0; index < device_count; ++index) {
            rows[static_cast<std::size_t>(index)].name =
                ggml_backend_dev_name(llama_model_get_device(model.get(), index));
        }
        AdapterRow host;
        host.kind = AdapterRowKind::Host;
        host.name = "Host";
        for (const auto& [buffer, memory] : llama_get_memory_breakdown(context.get())) {
            if (ggml_backend_buft_is_host(buffer)) {
                host.model = checkedAdd(host.model, memory.model);
                host.context = checkedAdd(host.context, memory.context);
                host.compute = checkedAdd(host.compute, memory.compute);
                continue;
            }
            auto* device = ggml_backend_buft_get_device(buffer);
            bool matched = false;
            for (std::int32_t index = 0; index < device_count; ++index) {
                if (llama_model_get_device(model.get(), index) == device) {
                    auto& row = rows[static_cast<std::size_t>(index)];
                    row.model = checkedAdd(row.model, memory.model);
                    row.context = checkedAdd(row.context, memory.context);
                    row.compute = checkedAdd(row.compute, memory.compute);
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                throw std::runtime_error(
                    std::string("unmapped llama.cpp buffer type '") +
                    ggml_backend_buft_name(buffer) + "'");
            }
        }
        rows.push_back(std::move(host));
        result.rows = std::move(rows);
    } catch (const InferencePlacementError&) {
        throw;
    } catch (const std::exception& error) {
        fail(InferencePlacementErrorCode::LlamaMetadataFailure,
             std::string("llama.cpp no_alloc measurement failed: ") + error.what());
    }
    return result;
}

[[nodiscard]] std::uint64_t projectLinearUpperBoundBytes(
    std::uint64_t first,
    std::uint64_t second,
    std::uint64_t third,
    std::uint32_t first_context,
    std::uint32_t second_context,
    std::uint32_t third_context,
    std::uint32_t target_context) {
    if (second < first || third < second ||
        second_context <= first_context ||
        third_context <= second_context ||
        target_context < third_context) {
        fail(InferencePlacementErrorCode::LlamaMetadataFailure,
             "cannot validate linear llama.cpp context memory scaling: bytes=" +
                 std::to_string(first) + "," + std::to_string(second) + "," +
                 std::to_string(third));
    }
    const auto first_delta = second - first;
    const auto second_delta = third - second;
    const auto first_context_delta =
        static_cast<std::uint64_t>(second_context - first_context);
    const auto second_context_delta =
        static_cast<std::uint64_t>(third_context - second_context);
    if (first_context_delta != second_context_delta) {
        fail(InferencePlacementErrorCode::LlamaMetadataFailure,
             "llama.cpp context memory did not scale linearly across probes");
    }
    const auto context_delta =
        static_cast<std::uint64_t>(target_context - third_context);
    if (context_delta != 0 &&
        std::max(first_delta, second_delta) >
            std::numeric_limits<std::uint64_t>::max() / context_delta) {
        fail(InferencePlacementErrorCode::ArithmeticOverflow,
             "projected llama.cpp context memory overflowed");
    }
    const auto slope = std::max(first_delta, second_delta);
    const auto numerator = slope * context_delta;
    const auto projected_delta =
        (numerator / first_context_delta) +
        (numerator % first_context_delta != 0 ? 1 : 0);
    return checkedAdd(third, projected_delta);
}

[[nodiscard]] std::uint64_t projectComputeUpperBoundBytes(
    std::uint64_t first,
    std::uint64_t second,
    std::uint64_t third,
    std::uint32_t first_context,
    std::uint32_t second_context,
    std::uint32_t third_context,
    std::uint32_t target_context) {
    if (second_context <= first_context ||
        third_context <= second_context ||
        target_context < third_context) {
        fail(InferencePlacementErrorCode::LlamaMetadataFailure,
             "cannot validate llama.cpp compute-memory projection contexts");
    }
    const auto first_context_delta =
        static_cast<std::uint64_t>(second_context - first_context);
    const auto second_context_delta =
        static_cast<std::uint64_t>(third_context - second_context);
    if (first_context_delta != second_context_delta) {
        fail(InferencePlacementErrorCode::LlamaMetadataFailure,
             "llama.cpp compute probes do not use uniform context increments");
    }
    const auto first_delta =
        first > second ? first - second : second - first;
    const auto second_delta =
        second > third ? second - third : third - second;
    const auto slope = std::max(first_delta, second_delta);
    const auto context_delta =
        static_cast<std::uint64_t>(target_context - third_context);
    if (context_delta != 0 &&
        slope > std::numeric_limits<std::uint64_t>::max() / context_delta) {
        fail(InferencePlacementErrorCode::ArithmeticOverflow,
             "projected llama.cpp compute memory overflowed");
    }
    const auto numerator = slope * context_delta;
    const auto projected_delta =
        (numerator / first_context_delta) +
        (numerator % first_context_delta != 0 ? 1 : 0);
    return checkedAdd(std::max({first, second, third}), projected_delta);
}

AdapterMeasurement measurePlacement(
    const InferencePlacementRequest& request,
    std::uint32_t n_ctx,
    std::int32_t n_gpu_layers,
    bool offload_kqv) {
    constexpr std::uint32_t kMaxDirectProbeContext = 6 * 1024;
    if (n_ctx <= kMaxDirectProbeContext) {
        return measure(request, n_ctx, n_gpu_layers, offload_kqv);
    }

    constexpr std::array<std::uint32_t, 3> probe_contexts{
        2 * 1024, 4 * 1024, 6 * 1024};
    std::array<AdapterMeasurement, 3> probes;
    for (std::size_t index = 0; index < probes.size(); ++index) {
        probes[index] = measure(
            request, probe_contexts[index], n_gpu_layers, offload_kqv);
        if (probes[index].actual_context != probe_contexts[index]) {
            fail(InferencePlacementErrorCode::PlacementInfeasible,
                 "llama.cpp changed a context-memory projection probe");
        }
    }
    if (probes[0].rows.size() != probes[1].rows.size() ||
        probes[1].rows.size() != probes[2].rows.size()) {
        fail(InferencePlacementErrorCode::LlamaMetadataFailure,
             "llama.cpp changed memory rows across context probes");
    }

    AdapterMeasurement result = probes[2];
    result.projected_context = true;
    for (std::size_t index = 0; index < result.rows.size(); ++index) {
        const auto& first = probes[0].rows[index];
        const auto& second = probes[1].rows[index];
        auto& third = result.rows[index];
        if (first.kind != second.kind || second.kind != third.kind ||
            first.name != second.name || second.name != third.name ||
            first.model != second.model || second.model != third.model) {
            fail(InferencePlacementErrorCode::LlamaMetadataFailure,
                 "llama.cpp changed model/device identity across context probes");
        }
        third.context = projectLinearUpperBoundBytes(
            first.context, second.context, third.context,
            probe_contexts[0], probe_contexts[1], probe_contexts[2], n_ctx);
        third.compute = projectComputeUpperBoundBytes(
            first.compute, second.compute, third.compute,
            probe_contexts[0], probe_contexts[1], probe_contexts[2], n_ctx);
    }
    result.actual_context = n_ctx;
    return result;
}

std::int32_t totalGpuLayers(const InferencePlacementRequest& request) {
    if (request.placement_profile == InferencePlacementProfile::CpuDominant) {
        if (!request.devices.empty()) {
            fail(InferencePlacementErrorCode::InvalidRequest,
                 "CpuDominant must not request accelerator devices");
        }
        return 0;
    }
    if (request.devices.empty()) {
        fail(InferencePlacementErrorCode::InvalidRequest,
             "GPU placement profile requires at least one explicit device");
    }
    std::uint64_t total = 0;
    for (const auto& device : request.devices) {
        if (device.gpu_layers == 0) {
            fail(InferencePlacementErrorCode::InvalidRequest,
                 "GPU profiles require an explicit non-zero layer count for each device");
        }
        total = checkedAdd(total, device.gpu_layers);
    }
    if (total > static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max())) {
        fail(InferencePlacementErrorCode::ArithmeticOverflow,
             "GPU layer total exceeds llama.cpp int32 range");
    }
    return static_cast<std::int32_t>(total);
}

std::vector<float> tensorSplit(const InferencePlacementRequest& request) {
    std::uint64_t layers = 0;
    for (const auto& device : request.devices) layers = checkedAdd(layers, device.gpu_layers);
    if (request.devices.empty()) return {};
    // llama_model_params owns only a borrowed pointer and the pinned backend
    // copies llama_max_devices() entries. Return a fully initialized vector
    // rather than exposing a short allocation to that boundary.
    std::vector<float> result(
        static_cast<std::size_t>(llama_max_devices()), 0.0F);
    float assigned = 0.0F;
    for (std::size_t index = 0; index + 1 < request.devices.size(); ++index) {
        const float weight =
            static_cast<float>(request.devices[index].gpu_layers) /
            static_cast<float>(layers);
        result[index] = weight;
        assigned += weight;
    }
    result[request.devices.size() - 1] = 1.0F - assigned;
    float sum = 0.0F;
    for (std::size_t index = 0; index < request.devices.size(); ++index) {
        if (!std::isfinite(result[index]) || result[index] <= 0.0F) {
            fail(InferencePlacementErrorCode::InvalidRequest,
                 "GPU tensor split must contain finite positive weights");
        }
        sum += result[index];
    }
    if (sum != 1.0F) {
        fail(InferencePlacementErrorCode::ArithmeticOverflow,
             "GPU tensor split normalization failed");
    }
    return result;
}

void validateLayerOwnership(
    const InferencePlacementRequest& request,
    const AdapterMeasurement& measurement,
    std::int32_t requested_layers) {
    if (request.devices.empty()) return;
    const auto split = tensorSplit(request);
    std::vector<float> cumulative(request.devices.size());
    float total = 0.0F;
    for (std::size_t index = 0; index < request.devices.size(); ++index) {
        total += split[index];
        cumulative[index] = total;
    }
    if (total <= 0.0F) {
        fail(InferencePlacementErrorCode::ArithmeticOverflow,
             "GPU tensor split has no usable layer allocation");
    }
    for (auto& point : cumulative) point /= total;

    std::vector<std::uint32_t> observed(request.devices.size());
    for (std::int32_t layer = 0; layer < requested_layers; ++layer) {
        const float point =
            static_cast<float>(layer) / static_cast<float>(requested_layers);
        auto owner = std::upper_bound(
            cumulative.begin(), cumulative.end(), point);
        if (owner == cumulative.end()) owner = cumulative.end() - 1;
        ++observed[static_cast<std::size_t>(
            std::distance(cumulative.begin(), owner))];
    }
    for (std::size_t index = 0; index < request.devices.size(); ++index) {
        if (observed[index] != request.devices[index].gpu_layers) {
            fail(InferencePlacementErrorCode::InvalidRequest,
                 "requested per-device layer split cannot be represented exactly "
                 "by the pinned llama.cpp layer splitter");
        }
    }
    if (requested_layers > measurement.model_layers + 1) {
        fail(InferencePlacementErrorCode::InvalidRequest,
             "requested GPU layers exceed the pinned model plus output layer");
    }
}

void validateHostInventory(const ModelHostInventory& host) {
    if (host.generation == 0 || host.available_ram_bytes == 0 ||
        host.available_backends.empty()) {
        fail(InferencePlacementErrorCode::InvalidRequest,
             "host inventory generation and capacities must be explicit");
    }
}

void validateRequest(const InferencePlacementRequest& request) {
    validateHostInventory(request.host);
    if (request.schema_version != 1 || request.model_id.empty() ||
        request.profile_id.empty() || request.gguf_path.empty() ||
        request.quantization.empty() || request.context_tokens == 0 ||
        request.batch_size == 0 || request.sequence_count == 0 ||
        !validDigest(request.artifact_sha256)) {
        fail(InferencePlacementErrorCode::InvalidRequest,
             "placement request is incomplete or has an unsupported schema");
    }
    if (request.placement_profile == InferencePlacementProfile::CpuDominant &&
        request.kv_residency == InferenceKvResidency::GpuOnly) {
        fail(InferencePlacementErrorCode::InvalidRequest,
             "CpuDominant requires explicit HOST_ONLY or authorized host-fallback KV residency");
    }
    if (request.devices.empty() &&
        request.kv_residency == InferenceKvResidency::GpuOnly) {
        fail(InferencePlacementErrorCode::InvalidRequest,
             "GPU KV residency requires an explicit accelerator device");
    }
    if (request.attention != "full" && request.attention != "flash" &&
        !request.attention.empty()) {
        fail(InferencePlacementErrorCode::UnsupportedCapability,
             "the pinned llama.cpp adapter supports only full and Flash Attention");
    }
    if (request.layer_loop_count != 0) {
        fail(InferencePlacementErrorCode::UnsupportedCapability,
             "model-defined layer looping has no verifiable pinned backend control");
    }
    if (!std::isfinite(request.moe_cache_cpu_share) ||
        request.moe_cache_cpu_share < 0.0F ||
        request.moe_cache_cpu_share > 1.0F) {
        fail(InferencePlacementErrorCode::InvalidRequest,
             "MoE cache CPU share must be finite and within [0, 1]");
    }
    if (request.moe_cache_size_bytes >
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        fail(InferencePlacementErrorCode::InvalidRequest,
             "MoE cache size exceeds the platform size_t range");
    }
    if (request.moe_cache_size_bytes == 0 &&
        request.moe_cache_cpu_share != 0.0F) {
        fail(InferencePlacementErrorCode::InvalidRequest,
             "MoE cache CPU share requires a non-zero native cache size");
    }
    if (request.moe_cache_size_bytes > request.host.available_vram_bytes) {
        fail(InferencePlacementErrorCode::PlacementInfeasible,
             "MoE cache size exceeds available device memory");
    }
    if (request.moe_resident_bytes != 0 || request.resident_moe_experts != 0) {
        fail(InferencePlacementErrorCode::UnsupportedCapability,
             "deterministic MoE expert residency and eviction are unsupported");
    }
    auto host_names = request.host.devices;
    std::sort(host_names.begin(), host_names.end());
    if (std::adjacent_find(host_names.begin(), host_names.end()) !=
        host_names.end()) {
        fail(InferencePlacementErrorCode::InvalidRequest,
             "host inventory contains a duplicate device");
    }
    const auto capacity = capacityByDevice(request.host);
    for (const auto& device : request.host.device_capacity) {
        if (std::find(host_names.begin(), host_names.end(), device.name) ==
            host_names.end()) {
            fail(InferencePlacementErrorCode::InvalidRequest,
                 "host device capacity identity '" + device.name +
                     "' is absent from the device inventory");
        }
    }
    for (const auto& name : host_names) {
        if (capacity.find(name) == capacity.end()) {
            fail(InferencePlacementErrorCode::InvalidRequest,
                 "host device '" + name + "' has no exact capacity");
        }
    }
    std::vector<std::string> names;
    for (const auto& device : request.devices) {
        const auto capacity_it = capacity.find(device.device);
        if (device.device.empty() || device.backend.empty() ||
            std::find(request.host.available_backends.begin(),
                      request.host.available_backends.end(),
                      device.backend) == request.host.available_backends.end() ||
            capacity_it == capacity.end() || capacity_it->second == 0 ||
            std::find(host_names.begin(), host_names.end(), device.device) ==
                host_names.end()) {
            fail(InferencePlacementErrorCode::BackendUnavailable,
                 "requested device is absent from the host inventory");
        }
        const auto host_device = std::find_if(
            request.host.device_capacity.begin(), request.host.device_capacity.end(),
            [&](const ModelHostDevice& item) { return item.name == device.device; });
        if (host_device == request.host.device_capacity.end() ||
            !equalBackend(host_device->backend, device.backend)) {
            fail(InferencePlacementErrorCode::BackendUnavailable,
                 "requested device backend disagrees with host inventory");
        }
        names.push_back(device.device);
    }
    if (!request.devices.empty()) {
        const auto& backend = request.devices.front().backend;
        if (std::any_of(request.devices.begin(), request.devices.end(),
                        [&](const InferenceDevicePlacement& device) {
                            return !equalBackend(device.backend, backend);
                        })) {
            fail(InferencePlacementErrorCode::InvalidRequest,
                 "one plan cannot combine different placement backends");
        }
    }
    std::sort(names.begin(), names.end());
    if (std::adjacent_find(names.begin(), names.end()) != names.end()) {
        fail(InferencePlacementErrorCode::InvalidRequest,
             "duplicate placement device");
    }
    if (request.draft_strategy == "none") {
        if (request.draft_model_bytes != 0 || request.lookup_table_bytes != 0) {
            fail(InferencePlacementErrorCode::InvalidRequest,
                 "draft strategy 'none' cannot reserve draft or lookup bytes");
        }
    } else if (request.draft_strategy == "draft-model") {
        if (request.draft_model_bytes == 0 || request.lookup_table_bytes != 0) {
            fail(InferencePlacementErrorCode::InvalidRequest,
                 "draft-model requires draft bytes and no lookup table");
        }
    } else if (request.draft_strategy == "prompt-lookup") {
        if (request.lookup_table_bytes == 0 || request.draft_model_bytes != 0) {
            fail(InferencePlacementErrorCode::InvalidRequest,
                 "prompt-lookup requires lookup bytes and no draft model");
        }
    } else if (request.draft_strategy != "native-multi-token" ||
               request.draft_model_bytes != 0 ||
               request.lookup_table_bytes != 0) {
        fail(InferencePlacementErrorCode::InvalidRequest,
             "unsupported or inconsistent closed draft strategy");
    }
}

bool measurementFits(
    const InferencePlacementRequest& request,
    const AdapterMeasurement& measurement) {
    const auto capacities = capacityByDevice(request.host);
    std::uint64_t host_model = 0;
    std::uint64_t host_kv = 0;
    std::uint64_t host_compute = 0;
    for (const auto& row : measurement.rows) {
        if (row.kind == AdapterRowKind::Host) {
            host_model = checkedAdd(host_model, row.model);
            host_kv = checkedAdd(host_kv, row.context);
            host_compute = checkedAdd(host_compute, row.compute);
            continue;
        }
        const auto required =
            checkedAdd(row.model, checkedAdd(row.context, row.compute));
        if (required == 0 &&
            std::find_if(request.devices.begin(), request.devices.end(),
                         [&](const InferenceDevicePlacement& device) {
                             return device.device == row.name;
                         }) == request.devices.end()) {
            continue;
        }
        const auto capacity = capacities.find(row.name);
        if (capacity == capacities.end()) {
            fail(InferencePlacementErrorCode::PlacementInfeasible,
                 "llama.cpp selected unrequested device '" + row.name + "'");
        }
        const auto non_kv_required =
            checkedAdd(row.model, checkedAdd(row.compute,
                                             request.safety_reserve_bytes));
        if (non_kv_required > capacity->second) {
            fail(InferencePlacementErrorCode::PlacementInfeasible,
                 "device weights, compute and reserve do not fit before GPU KV");
        }
        if (row.context > capacity->second - non_kv_required) {
            return false;
        }
    }
    for (const auto& device : request.devices) {
        const auto row = std::find_if(
            measurement.rows.begin(), measurement.rows.end(),
            [&](const AdapterRow& item) {
                return item.kind == AdapterRowKind::Device &&
                       item.name == device.device &&
                       checkedAdd(item.model,
                                  checkedAdd(item.context, item.compute)) != 0;
            });
        if (row == measurement.rows.end()) {
            fail(InferencePlacementErrorCode::PlacementInfeasible,
                 "llama.cpp did not allocate any memory on requested device '" +
                     device.device + "'");
        }
    }
    const auto resident_model =
        (request.use_mmap || request.use_mlock)
            ? std::uint64_t{0}
            : host_model;
    const auto locked_model =
        request.use_mlock ? host_model : 0;
    const auto host_non_kv_required = checkedAdd(
        resident_model,
        checkedAdd(locked_model,
                   checkedAdd(host_compute,
                   checkedAdd(request.draft_model_bytes,
                   checkedAdd(request.lookup_table_bytes,
                   checkedAdd(request.moe_resident_bytes,
                              request.safety_reserve_bytes))))));
    if (host_non_kv_required > request.host.available_ram_bytes) {
        fail(InferencePlacementErrorCode::PlacementInfeasible,
             "host model, compute and reserve do not fit before GPU KV");
    }
    return host_kv <= request.host.available_ram_bytes -
                          host_non_kv_required;
}

std::string requestFingerprint(const InferencePlacementRequest& request) {
    json devices = json::array();
    for (const auto& device : request.devices) {
        devices.push_back({
            {"device", device.device},
            {"backend", device.backend},
            {"gpu_layers", device.gpu_layers}
        });
    }
    return sha256Text(json{
        {"schema_version", request.schema_version},
        {"profile_id", request.profile_id},
        {"model_id", request.model_id},
        {"artifact_sha256", request.artifact_sha256},
        {"gguf_path", request.gguf_path.lexically_normal().generic_string()},
        {"quantization", request.quantization},
        {"attention", request.attention},
        {"draft_strategy", request.draft_strategy},
        {"placement_profile", toString(request.placement_profile)},
        {"host", request.host.toJson()},
        {"context_tokens", request.context_tokens},
        {"output_tokens", request.output_tokens},
        {"batch_size", request.batch_size},
        {"sequence_count", request.sequence_count},
        {"reduced_context_tokens", request.reduced_context_tokens},
        {"safety_reserve_bytes", request.safety_reserve_bytes},
        {"draft_model_bytes", request.draft_model_bytes},
        {"lookup_table_bytes", request.lookup_table_bytes},
        {"moe_resident_bytes", request.moe_resident_bytes},
        {"resident_moe_experts", request.resident_moe_experts},
        {"moe_cache_size_bytes", request.moe_cache_size_bytes},
        {"moe_cache_cpu_share", request.moe_cache_cpu_share},
        {"layer_loop_count", request.layer_loop_count},
        {"kv_cache_precision", request.kv_cache_precision},
        {"kv_residency", toString(request.kv_residency)},
        {"devices", std::move(devices)},
        {"use_mmap", request.use_mmap},
        {"use_mlock", request.use_mlock}
    }.dump());
}

std::string decisionDigest(const InferencePlacementPlan& plan) {
    auto verified = plan;
    verified.decision_digest.clear();
    return sha256Text(plan.request_fingerprint + "\n" + verified.toJson().dump());
}

} // namespace

InferencePlacementError::InferencePlacementError(
    InferencePlacementErrorCode code, std::string reason)
    : std::runtime_error(std::move(reason)), code_(code) {}

InferencePlacementErrorCode InferencePlacementError::code() const noexcept {
    return code_;
}

const char* toString(InferencePlacementErrorCode code) {
    switch (code) {
        case InferencePlacementErrorCode::InvalidRequest: return "INVALID_REQUEST";
        case InferencePlacementErrorCode::UnsupportedCapability: return "UNSUPPORTED_CAPABILITY";
        case InferencePlacementErrorCode::ArtifactIoFailure: return "ARTIFACT_IO_FAILURE";
        case InferencePlacementErrorCode::ArtifactDigestMismatch: return "ARTIFACT_DIGEST_MISMATCH";
        case InferencePlacementErrorCode::BackendUnavailable: return "BACKEND_UNAVAILABLE";
        case InferencePlacementErrorCode::PlacementInfeasible: return "PLACEMENT_INFEASIBLE";
        case InferencePlacementErrorCode::ArithmeticOverflow: return "ARITHMETIC_OVERFLOW";
        case InferencePlacementErrorCode::LlamaMetadataFailure: return "LLAMA_METADATA_FAILURE";
    }
    return "INVALID_REQUEST";
}

const char* toString(InferencePlacementProfile profile) {
    switch (profile) {
        case InferencePlacementProfile::Exact: return "exact";
        case InferencePlacementProfile::Preferred: return "preferred";
        case InferencePlacementProfile::ReducedContext: return "reduced-context";
        case InferencePlacementProfile::CpuDominant: return "cpu-dominant";
    }
    return "invalid";
}

const char* toString(InferenceKvResidency residency) {
    switch (residency) {
        case InferenceKvResidency::GpuOnly: return "gpu-only";
        case InferenceKvResidency::HostOnly: return "host-only";
        case InferenceKvResidency::PreferGpuWithHostIfInfeasible:
            return "prefer-gpu-with-host-if-infeasible";
    }
    return "invalid";
}

InferencePlacementPlan InferencePlacementPlanner::plan(
    const InferencePlacementRequest& request) {
    validateRequest(request);
    const auto digest = sha256File(request.gguf_path);
    if (digest != request.artifact_sha256) {
        fail(InferencePlacementErrorCode::ArtifactDigestMismatch,
             "GGUF artifact SHA-256 does not match the pinned artifact identity");
    }
    const auto gguf = inspectGguf(request.gguf_path);
    const auto n_ctx = selectedContext(request);
    const auto gpu_layers = totalGpuLayers(request);
    bool offload_kqv = request.kv_residency != InferenceKvResidency::HostOnly;
    auto measurement = measurePlacement(request, n_ctx, gpu_layers, offload_kqv);
    validateLayerOwnership(request, measurement, gpu_layers);
    if (!equalBackend(measurement.quantization, request.quantization)) {
        fail(InferencePlacementErrorCode::ArtifactDigestMismatch,
             "GGUF tensor quantization does not match the pinned quantization");
    }
    if (measurement.actual_context != n_ctx) {
        fail(InferencePlacementErrorCode::PlacementInfeasible,
             "llama.cpp changed the explicitly requested context");
    }
    bool host_fallback_used = false;
    if (request.kv_residency ==
            InferenceKvResidency::PreferGpuWithHostIfInfeasible &&
        !measurementFits(request, measurement)) {
        offload_kqv = false;
        measurement = measurePlacement(request, n_ctx, gpu_layers, false);
        validateLayerOwnership(request, measurement, gpu_layers);
        if (!equalBackend(measurement.quantization, request.quantization) ||
            measurement.actual_context != n_ctx) {
            fail(InferencePlacementErrorCode::PlacementInfeasible,
                 "host KV fallback did not preserve the exact llama.cpp measurement");
        }
        host_fallback_used = true;
    }

    const auto capacities = capacityByDevice(request.host);
    InferencePlacementPlan result;
    result.schema_version = 4;
    result.profile_id = request.profile_id;
    result.model_id = request.model_id;
    result.artifact_sha256 = digest;
    result.quantization = request.quantization;
    result.quantization_digest =
        sha256Text(digest + "\n" + request.quantization);
    result.placement_profile = toString(request.placement_profile);
    result.host_inventory_generation = request.host.generation;
    result.request_fingerprint = requestFingerprint(request);
    result.runtime_slot_id =
        "inference:" + sha256Text(result.request_fingerprint);
    result.effective_backend = request.devices.empty()
        ? "cpu" : request.devices.front().backend;
    result.artifact_file_bytes = gguf.file_bytes;
    result.gguf_tensor_bytes = gguf.tensor_bytes;
    result.maximum_kv_tokens = n_ctx;
    result.kv_cache_precision = request.kv_cache_precision;
    result.kv_residency = toString(request.kv_residency);
    switch (request.kv_residency) {
        case InferenceKvResidency::GpuOnly:
            result.kv_residency_policy = RuntimeKvResidencyPolicy::GpuOnly;
            break;
        case InferenceKvResidency::HostOnly:
            result.kv_residency_policy = RuntimeKvResidencyPolicy::HostOnly;
            break;
        case InferenceKvResidency::PreferGpuWithHostIfInfeasible:
            result.kv_residency_policy =
                RuntimeKvResidencyPolicy::PreferGpuWithHostIfInfeasible;
            break;
    }
    result.offload_kqv = offload_kqv;
    result.kv_host_fallback_used = host_fallback_used;
    result.kv_placement_reason =
        host_fallback_used
            ? InferenceKvPlacementReasonCode::AuthorizedHostFallback
            : (offload_kqv
                   ? InferenceKvPlacementReasonCode::ExactGpu
                   : InferenceKvPlacementReasonCode::ExplicitHost);
    result.attention = request.attention.empty() ? "full" : request.attention;
    result.draft_strategy = request.draft_strategy;
    result.draft_resident_bytes = request.draft_model_bytes;
    result.lookup_table_bytes = request.lookup_table_bytes;
    result.moe_resident_bytes = request.moe_resident_bytes;
    result.resident_moe_experts = request.resident_moe_experts;
    result.moe_cache_size_bytes = request.moe_cache_size_bytes;
    result.moe_cache_cpu_share = request.moe_cache_cpu_share;
    result.safety_reserve_bytes = request.safety_reserve_bytes;
    result.expected_model_file_io_bytes = gguf.file_bytes;
    result.expected_page_io_bytes = request.use_mmap ? gguf.tensor_bytes : 0;
    result.mmap_resident_bytes = 0;
    result.mlock_resident_bytes = 0;

    std::uint64_t model_host = 0;
    std::uint64_t context_host = 0;
    std::uint64_t compute_host = 0;
    for (const auto& row : measurement.rows) {
        if (row.kind == AdapterRowKind::Host) {
            model_host = checkedAdd(model_host, row.model);
            context_host = checkedAdd(context_host, row.context);
            compute_host = checkedAdd(compute_host, row.compute);
            continue;
        }
        const auto required =
            checkedAdd(row.model, checkedAdd(row.context, row.compute));
        // A zero-allocation row is only an inventory observation. It is never
        // an effective placement, including for an explicitly requested GPU.
        if (required == 0) {
            continue;
        }
        auto it = capacities.find(row.name);
        if (it == capacities.end()) {
            fail(InferencePlacementErrorCode::PlacementInfeasible,
                 "llama.cpp selected unrequested device '" + row.name + "'");
        }
        const auto non_kv_required =
            checkedAdd(row.model, checkedAdd(row.compute,
                                             request.safety_reserve_bytes));
        if (non_kv_required > it->second) {
            fail(InferencePlacementErrorCode::PlacementInfeasible,
                 "device '" + row.name +
                     "' weights, compute and reserve exceed exact inventory");
        }
        if (row.context > it->second - non_kv_required) {
            fail(InferencePlacementErrorCode::PlacementInfeasible,
                 "device '" + row.name +
                     "' exact GPU KV bytes cannot fit after weights, compute and reserve");
        }
        result.effective_devices.push_back(row.name);
        if (row.model != 0) {
            result.model_bytes_per_device[row.name] = row.model;
        }
        if (row.context != 0) {
            result.kv_bytes_per_device[row.name] = row.context;
        }
        if (row.compute != 0) {
            result.compute_bytes_per_device[row.name] = row.compute;
        }
    }
    for (const auto& device : request.devices) {
        const auto active = std::find(
            result.effective_devices.begin(), result.effective_devices.end(),
            device.device);
        if (active == result.effective_devices.end()) {
            fail(InferencePlacementErrorCode::PlacementInfeasible,
                 "llama.cpp did not allocate any memory on requested device '" +
                     device.device + "'");
        }
    }
    result.model_resident_ram_bytes = model_host;
    result.mmap_resident_bytes = request.use_mmap ? model_host : 0;
    result.mlock_resident_bytes = request.use_mlock ? model_host : 0;
    const auto anonymous_host_model_bytes =
        (request.use_mmap || request.use_mlock)
            ? std::uint64_t{0}
            : model_host;
    // Host model residency is represented once as anonymous, mmap, or mlock.
    // Context and compute remain separate exact fields and are reserved by the
    // admission/compute contracts rather than being folded into model RAM.
    result.cpu_resident_bytes = anonymous_host_model_bytes;
    result.kv_bytes_host = context_host;
    result.compute_bytes_host = compute_host;
    result.maximum_kv_bytes =
        std::accumulate(result.kv_bytes_per_device.begin(),
                        result.kv_bytes_per_device.end(),
                        context_host,
                        [](std::uint64_t sum, const auto& item) {
                            return checkedAdd(sum, item.second);
                        });
    result.runtime_compute_buffer_bytes =
        checkedAdd(compute_host, std::accumulate(
            result.compute_bytes_per_device.begin(),
            result.compute_bytes_per_device.end(), std::uint64_t{0},
            [](std::uint64_t sum, const auto& item) {
                return checkedAdd(sum, item.second);
            }));

    std::uint64_t aggregate_device_bytes = 0;
    for (const auto& device : request.devices) {
        const auto model_it =
            result.model_bytes_per_device.find(device.device);
        const auto context_it =
            result.kv_bytes_per_device.find(device.device);
        const auto compute_it =
            result.compute_bytes_per_device.find(device.device);
        const auto model_bytes = model_it == result.model_bytes_per_device.end()
            ? std::uint64_t{0}
            : model_it->second;
        const auto context_bytes =
            context_it == result.kv_bytes_per_device.end()
                ? std::uint64_t{0}
                : context_it->second;
        const auto compute_bytes =
            compute_it == result.compute_bytes_per_device.end()
                ? std::uint64_t{0}
                : compute_it->second;
        aggregate_device_bytes = checkedAdd(
            aggregate_device_bytes,
            checkedAdd(model_bytes,
                       checkedAdd(context_bytes,
                                  checkedAdd(compute_bytes,
                                             request.safety_reserve_bytes))));
    }
    if (request.host.available_vram_bytes != 0 &&
        aggregate_device_bytes > request.host.available_vram_bytes) {
        fail(InferencePlacementErrorCode::PlacementInfeasible,
             "exact aggregate GPU weights, KV, compute and reserves exceed VRAM");
    }

    for (const auto& device : request.devices) {
        result.gpu_layers_per_device[device.device] = device.gpu_layers;
        RuntimeDeviceReservation reservation;
        reservation.device = device.device;
        reservation.backend = device.backend;
        reservation.gpu_layers = device.gpu_layers;
        if (const auto it = result.model_bytes_per_device.find(device.device);
            it != result.model_bytes_per_device.end()) {
            reservation.model_bytes = it->second;
        }
        if (const auto it = result.kv_bytes_per_device.find(device.device);
            it != result.kv_bytes_per_device.end()) {
            reservation.context_bytes = it->second;
        }
        if (const auto it = result.compute_bytes_per_device.find(device.device);
            it != result.compute_bytes_per_device.end()) {
            reservation.compute_bytes = it->second;
        }
        const auto reservation_total = checkedAdd(
            reservation.model_bytes,
            checkedAdd(reservation.context_bytes, reservation.compute_bytes));
        if (reservation_total > capacities.at(device.device) ||
            request.safety_reserve_bytes >
                capacities.at(device.device) - reservation_total) {
            fail(InferencePlacementErrorCode::PlacementInfeasible,
                 "runtime reservation overcommits device '" + device.device + "'");
        }
        result.device_reservations.push_back(std::move(reservation));
    }
    const auto host_non_kv_required = checkedAdd(
        result.cpu_resident_bytes,
        checkedAdd(result.mlock_resident_bytes,
                   checkedAdd(compute_host,
                   checkedAdd(request.draft_model_bytes,
                              checkedAdd(request.lookup_table_bytes,
                                         checkedAdd(request.moe_resident_bytes,
                                                    request.safety_reserve_bytes))))));
    if (host_non_kv_required > request.host.available_ram_bytes) {
        fail(InferencePlacementErrorCode::PlacementInfeasible,
             "exact host model, compute, draft, lookup, MoE and reserve bytes exceed RAM");
    }
    if (result.kv_bytes_host >
        request.host.available_ram_bytes - host_non_kv_required) {
        fail(InferencePlacementErrorCode::PlacementInfeasible,
             "exact host KV bytes cannot fit after weights, compute and RAM reserve");
    }
    result.admission_reason =
        std::string("exact no_alloc placement profile=") +
        toString(request.placement_profile) +
        (measurement.projected_context
              ? "; context-memory=validated-linear-upper-bound"
              : "; context-memory=direct");
    result.reason_code = ModelSelectionReasonCode::Selected;

    auto digest_plan = result;
    digest_plan.decision_digest.clear();
    result.decision_digest = decisionDigest(digest_plan);
    return result;
}

InferenceLlamaParameters InferencePlacementPlanner::toLlamaParameters(
    const InferencePlacementPlan& plan,
    const InferencePlacementRequest& request) {
    if (plan.schema_version != 4 || plan.decision_digest.empty() ||
        !validDigest(plan.request_fingerprint) ||
        plan.request_fingerprint != requestFingerprint(request)) {
        fail(InferencePlacementErrorCode::InvalidRequest,
             "plan and request are not the same pinned placement decision");
    }
    if (decisionDigest(plan) != plan.decision_digest) {
        fail(InferencePlacementErrorCode::InvalidRequest,
             "placement decision digest is invalid");
    }
    InferenceLlamaParameters result;
    result.n_gpu_layers = totalGpuLayers(request);
    result.devices.reserve(request.devices.size());
    result.tensor_split = tensorSplit(request);
    result.split_mode = "layer";
    for (const auto& device : request.devices) result.devices.push_back(device.device);
    result.use_mmap = request.use_mmap;
    result.use_mlock = request.use_mlock;
    result.n_ctx = selectedContext(request);
    result.n_batch = request.batch_size;
    result.n_ubatch = request.batch_size;
    result.n_seq_max = request.sequence_count;
    result.kv_cache_precision = request.kv_cache_precision;
    result.offload_kqv = plan.offload_kqv;
    result.flash_attention = request.attention == "flash";
    result.load_mtp = request.draft_strategy == "native-multi-token";
    result.moe_cache_size_bytes = request.moe_cache_size_bytes;
    result.moe_cache_cpu_share = request.moe_cache_cpu_share;
    return result;
}

} // namespace themis::llm
