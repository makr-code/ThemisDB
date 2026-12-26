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

llama_load_mode loadMode(const InferencePlacementRequest& request) {
    if (request.use_mmap && request.use_mlock) return LLAMA_LOAD_MODE_MMAP_MLOCK;
    if (request.use_mmap) return LLAMA_LOAD_MODE_MMAP;
    if (request.use_mlock) return LLAMA_LOAD_MODE_MLOCK;
    return LLAMA_LOAD_MODE_NONE;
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
    if (total > std::numeric_limits<std::uint32_t>::max()) {
        fail(InferencePlacementErrorCode::ArithmeticOverflow,
             "context and output token total exceeds llama.cpp uint32 range");
    }
    return static_cast<std::uint32_t>(total);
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
    std::string quantization;
};

AdapterMeasurement measure(const InferencePlacementRequest& request,
                           std::uint32_t n_ctx,
                           std::int32_t n_gpu_layers) {
    std::vector<ggml_backend_dev_t> selected_devices;
    if (n_gpu_layers != 0) selected_devices = resolveDevices(request);
    auto split = tensorSplit(request);

    auto model_params = llama_model_default_params();
    model_params.n_gpu_layers = n_gpu_layers;
    model_params.load_mode = loadMode(request);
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
        context.reset(llama_init_from_model(model.get(), context_params));
        if (!context) throw std::runtime_error("llama_init_from_model failed");
        result.train_context = llama_model_n_ctx_train(model.get());
        result.actual_context = llama_n_ctx(context.get());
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
    std::vector<float> result;
    result.reserve(request.devices.size());
    for (const auto& device : request.devices) {
        const float weight = layers == 0
            ? 1.0F / static_cast<float>(std::max<std::size_t>(1, request.devices.size()))
            : static_cast<float>(device.gpu_layers) / static_cast<float>(layers);
        result.push_back(weight);
    }
    return result;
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
    const auto capacity = capacityByDevice(request.host);
    std::vector<std::string> names;
    for (const auto& device : request.devices) {
        const auto capacity_it = capacity.find(device.device);
        if (device.device.empty() || device.backend.empty() ||
            std::find(request.host.available_backends.begin(),
                      request.host.available_backends.end(),
                      device.backend) == request.host.available_backends.end() ||
            capacity_it == capacity.end() || capacity_it->second == 0) {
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
        if (request.devices.size() != 1) {
            fail(InferencePlacementErrorCode::PlacementInfeasible,
                 "the pinned llama.cpp adapter cannot expose exact per-device "
                 "layer ownership for one multi-device plan");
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
    if ((request.moe_resident_bytes == 0) !=
        (request.resident_moe_experts == 0)) {
        fail(InferencePlacementErrorCode::InvalidRequest,
             "MoE resident bytes and expert count must both be zero or non-zero");
    }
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
        {"kv_cache_precision", request.kv_cache_precision},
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
    const auto measurement = measure(request, n_ctx, gpu_layers);
    if (!equalBackend(measurement.quantization, request.quantization)) {
        fail(InferencePlacementErrorCode::ArtifactDigestMismatch,
             "GGUF tensor quantization does not match the pinned quantization");
    }
    if (measurement.actual_context != n_ctx) {
        fail(InferencePlacementErrorCode::PlacementInfeasible,
             "llama.cpp changed the explicitly requested context");
    }

    const auto capacities = capacityByDevice(request.host);
    InferencePlacementPlan result;
    result.schema_version = 2;
    result.profile_id = request.profile_id;
    result.model_id = request.model_id;
    result.artifact_sha256 = digest;
    result.quantization = request.quantization;
    result.quantization_digest =
        sha256Text(digest + "\n" + request.quantization);
    result.placement_profile = toString(request.placement_profile);
    result.host_inventory_generation = request.host.generation;
    result.request_fingerprint = requestFingerprint(request);
    result.effective_backend = request.devices.empty()
        ? "cpu" : request.devices.front().backend;
    result.artifact_file_bytes = gguf.file_bytes;
    result.gguf_tensor_bytes = gguf.tensor_bytes;
    result.maximum_kv_tokens = n_ctx;
    result.kv_cache_precision = request.kv_cache_precision;
    result.attention = request.attention.empty() ? "full" : request.attention;
    result.draft_strategy = request.draft_strategy;
    result.draft_resident_bytes = request.draft_model_bytes;
    result.lookup_table_bytes = request.lookup_table_bytes;
    result.moe_resident_bytes = request.moe_resident_bytes;
    result.resident_moe_experts = request.resident_moe_experts;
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
            // llama.cpp may enumerate backends even when no tensor or context
            // buffer was assigned to them. Such rows are inventory observations,
            // not placement decisions. Ignore strictly zero-allocation rows when
            // the device was not explicitly requested. Requested devices with zero
            // allocation are rejected below because they never become effective.
            if (required == 0 &&
                std::find_if(request.devices.begin(), request.devices.end(),
                             [&](const InferenceDevicePlacement& device) {
                                 return device.device == row.name;
                             }) == request.devices.end()) {
                continue;
            }
        auto it = capacities.find(row.name);
        if (it == capacities.end()) {
            fail(InferencePlacementErrorCode::PlacementInfeasible,
                 "llama.cpp selected unrequested device '" + row.name + "'");
        }
        const auto reserved = checkedAdd(required, request.safety_reserve_bytes);
        if (reserved > it->second) {
            fail(InferencePlacementErrorCode::PlacementInfeasible,
                 "device '" + row.name + "' exact no_alloc memory exceeds inventory");
        }
        result.effective_devices.push_back(row.name);
        result.model_bytes_per_device[row.name] = row.model;
        result.context_bytes_per_device[row.name] = row.context;
        result.compute_bytes_per_device[row.name] = row.compute;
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
    result.cpu_resident_bytes =
        checkedAdd(anonymous_host_model_bytes,
                   checkedAdd(context_host, compute_host));
    result.maximum_kv_bytes =
        std::accumulate(result.context_bytes_per_device.begin(),
                        result.context_bytes_per_device.end(),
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

    for (const auto& device : request.devices) {
        result.gpu_layers_per_device[device.device] = device.gpu_layers;
    }
    const auto host_required = checkedAdd(
        result.cpu_resident_bytes,
        checkedAdd(result.mlock_resident_bytes,
                   checkedAdd(request.draft_model_bytes,
                              checkedAdd(request.lookup_table_bytes,
                                         checkedAdd(request.moe_resident_bytes,
                                                    request.safety_reserve_bytes)))));
    if (host_required > request.host.available_ram_bytes) {
        fail(InferencePlacementErrorCode::PlacementInfeasible,
             "exact RAM, draft, lookup, MoE and reserve bytes exceed inventory");
    }
    result.admission_reason =
        std::string("exact no_alloc placement profile=") + toString(request.placement_profile);
    result.reason_code = ModelSelectionReasonCode::Selected;

    auto digest_plan = result;
    digest_plan.decision_digest.clear();
    result.decision_digest = decisionDigest(digest_plan);
    return result;
}

InferenceLlamaParameters InferencePlacementPlanner::toLlamaParameters(
    const InferencePlacementPlan& plan,
    const InferencePlacementRequest& request) {
    if (plan.schema_version != 2 || plan.decision_digest.empty() ||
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
    for (const auto& device : request.devices) result.devices.push_back(device.device);
    result.use_mmap = request.use_mmap;
    result.use_mlock = request.use_mlock;
    result.n_ctx = selectedContext(request);
    result.n_batch = request.batch_size;
    result.n_ubatch = request.batch_size;
    result.n_seq_max = request.sequence_count;
    result.kv_cache_precision = request.kv_cache_precision;
    result.flash_attention = request.attention == "flash";
    return result;
}

} // namespace themis::llm
