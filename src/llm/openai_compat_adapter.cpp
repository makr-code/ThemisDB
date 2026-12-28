/**
 * @file openai_compat_adapter.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 100/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#include "llm/openai_compat_adapter.h"
#include "llm/inference_input_limits.h"
#include <nlohmann/json.hpp>
#include <chrono>
#include <cmath>
#include <numeric>
#include <random>
#include <sstream>
#include <iomanip>
#include <variant>

namespace themis {
namespace llm {

// ─────────────────────────────────────────────────────────────────────────────
// Internal helpers
// ─────────────────────────────────────────────────────────────────────────────

namespace {

/**
 * @brief Now Unix.
 * @return Return value.
 * @details Calls: std::chrono::system_clock::now(), time_since_epoch(), count().
 */
int64_t nowUnix() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string randomHex(size_t bytes = 12) {
    std::random_device rd = {};
    std::mt19937_64 gen(rd());
    std::uniform_int_distribution<uint64_t> dist;

    std::ostringstream oss = {};
    while (bytes > 0) {
        uint64_t val = dist(gen);
        size_t chunk = std::min(bytes, size_t{8});
        for (size_t i = 0; i < chunk; ++i) {
            oss << std::hex << std::setw(2) << std::setfill('0')
                << ((val >> (i * 8)) & 0xFF);
        }
        bytes -= chunk;
    }
    return oss.str();
}

} // anonymous namespace

// ─────────────────────────────────────────────────────────────────────────────
// Public API
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Generate Completion Id.
 * @return Return value.
 * @details Calls: randomHex().
 */
std::string OpenAICompatAdapter::generateCompletionId() {
    return "chatcmpl-" + randomHex(12);
}

// ─────────────────────────────────────────────────────────────────────────────

std::variant<InferenceRequest, std::string>
OpenAICompatAdapter::parseRequest(const json& body) {
    InferenceRequest req;

    try {
        if (body.contains("selection_profile")) {
            req.selection_profile =
                ModelSelectionProfile::fromJson(body.at("selection_profile"));
        }
        if (body.contains("host_inventory")) {
            const auto& value = body.at("host_inventory");
            if (!value.is_object() ||
                value.value("schema_version", 0U) !=
                    ModelHostInventory::kSchemaVersion ||
                !value.contains("generation") ||
                !value.at("generation").is_number_unsigned()) {
                return std::string{"host_inventory has invalid schema"};
            }
            ModelHostInventory host;
            host.schema_version = ModelHostInventory::kSchemaVersion;
            host.generation = value.at("generation").get<std::uint64_t>();
            host.available_ram_bytes =
                value.value("available_ram_bytes", std::uint64_t{0});
            host.available_vram_bytes =
                value.value("available_vram_bytes", std::uint64_t{0});
            host.disk_io_budget_bytes =
                value.value("disk_io_budget_bytes", std::uint64_t{0});
            host.available_backends =
                value.value("available_backends", std::vector<std::string>{});
            host.devices = value.value("devices", std::vector<std::string>{});
            if (value.contains("device_capacity")) {
                for (const auto& item : value.at("device_capacity")) {
                    ModelHostDevice device;
                    device.name = item.at("name").get<std::string>();
                    device.backend = item.at("backend").get<std::string>();
                    device.available_vram_bytes =
                        item.at("available_vram_bytes").get<std::uint64_t>();
                    host.device_capacity.push_back(std::move(device));
                }
            }
            req.selection_host_inventory = std::move(host);
        }
        if (req.selection_profile && !req.selection_host_inventory) {
            return std::string{
                "host_inventory is required with selection_profile"};
        }
        if (!req.selection_profile && req.selection_host_inventory) {
            return std::string{
                "selection_profile is required with host_inventory"};
        }
    } catch (const ModelContractError& error) {
        return std::string{"invalid selection contract: "} + error.what();
    } catch (const std::exception&) {
        return std::string{"host_inventory is malformed"};
    }

    // ── model ──────────────────────────────────────────────────────────────
    if (body.contains("model")) {
        if (!body["model"].is_string() || body["model"].get<std::string>().empty()) {
            return std::string{"model must be a non-empty string when supplied"};
        }
        req.model_id = body["model"].get<std::string>();
    }

    // ── messages (required) ────────────────────────────────────────────────
    if (!body.contains("messages") || !body["messages"].is_array()) {
        return std::string{"Missing or invalid 'messages' array"};
    }
    const json& messages = body["messages"];
    if (messages.empty()) {
        return std::string{"'messages' array must not be empty"};
    }

    std::optional<std::string> system_prompt;
    std::string prompt = {};
    std::string err = extractPrompts(messages, system_prompt, prompt);
    if (!err.empty()) {
        return err;
    }
    req.system_prompt = std::move(system_prompt);
    req.prompt        = std::move(prompt);

    // ── temperature ────────────────────────────────────────────────────────
    if (body.contains("temperature")) {
        const auto& t = body["temperature"];
        if (!t.is_number()) {
            return std::string{"temperature must be numeric"};
        }
        req.temperature = static_cast<float>(t.get<double>());
    }

    // ── max_tokens ─────────────────────────────────────────────────────────
    if (body.contains("max_tokens")) {
        const auto& m = body["max_tokens"];
        if (!m.is_number_integer() || m < 1 || m > kMaxInferenceTokens) {
            return std::string{"max_tokens must be between 1 and 4096"};
        }
        req.max_tokens = m.get<int>();
    }
    // OpenAI spec also accepts max_completion_tokens (o1-series alias)
    if (body.contains("max_completion_tokens")) {
        const auto& m = body["max_completion_tokens"];
        if (!m.is_number_integer() || m < 1 || m > kMaxInferenceTokens) {
            return std::string{"max_completion_tokens must be between 1 and 4096"};
        }
        req.max_tokens = m.get<int>();
    }
    if (!std::isfinite(req.temperature) || req.temperature < 0.0f || req.temperature > 2.0f) {
        return std::string{"temperature must be between 0 and 2"};
    }

    // ── top_p ──────────────────────────────────────────────────────────────
    if (body.contains("top_p")) {
        const auto& v = body["top_p"];
        if (!v.is_number()) {
            return std::string{"top_p must be numeric"};
        }
        req.top_p = static_cast<float>(v.get<double>());
    }
    if (!std::isfinite(req.top_p) || req.top_p < 0.0f || req.top_p > 1.0f) {
        return std::string{"top_p must be between 0 and 1"};
    }
    if (!detail::promptWithinByteLimit(req)) {
        return std::string{"combined prompt and system_prompt exceed the 1 MiB byte limit"};
    }

    // ── stop ───────────────────────────────────────────────────────────────
    if (body.contains("stop")) {
        const auto& s = body["stop"];
        if (s.is_string()) {
            req.stop_sequences.push_back(s.get<std::string>());
        } else if (s.is_array()) {
            for (const auto& item : s) {
                if (item.is_string()) {
                    req.stop_sequences.push_back(item.get<std::string>());
                }
            }
        }
    }

    // ── tools ──────────────────────────────────────────────────────────────
    // The OpenAI tools format:
    //   [{"type":"function","function":{"name":"...","description":"...","parameters":{...}}}]
    if (body.contains("tools") && body["tools"].is_array()) {
        for (const auto& tool_obj : body["tools"]) {
            if (!tool_obj.is_object()) {
              continue;
            }

            // Unwrap the optional "function" wrapper
            const json* fn = nullptr;
            if (tool_obj.contains("function") && tool_obj["function"].is_object()) {
                fn = &tool_obj["function"];
            } else {
                fn = &tool_obj;
            }

            ToolDefinition td = {};
            if (fn->contains("name") && (*fn)["name"].is_string()) {
                td.name = (*fn)["name"].get<std::string>();
            }
            if (fn->contains("description") && (*fn)["description"].is_string()) {
                td.description = (*fn)["description"].get<std::string>();
            }
            if (fn->contains("parameters") && (*fn)["parameters"].is_object()) {
                td.parameters = (*fn)["parameters"];
            }

            if (!td.name.empty()) {
                req.tools.push_back(std::move(td));
            }
        }
    }

    return req;
}

// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Build Response.
 * @param[in] response Input parameter.
 * @param[in] model_id Identifier of the model.
 * @param[in] completion_id Identifier of the completion.
 * @return Return value.
 * @details Calls: empty(), generateCompletionId(), nowUnix(), json::array(), size(), push_back(), randomHex(), dump().
 */
json OpenAICompatAdapter::buildResponse(
    const InferenceResponse& response,
    const std::string& model_id,
    const std::string& completion_id) {

    const std::string id = completion_id.empty()
        ? generateCompletionId()
        : completion_id;

    const int64_t created = nowUnix();

    // Finish reason: if tool calls were generated use "tool_calls", else "stop"
    std::string finish_reason = "stop";

    // Build the assistant message
    json message;
    message["role"] = "assistant";

    if (!response.tool_calls.empty()) {
        finish_reason = "tool_calls";
        message["content"] = nullptr;  // OpenAI spec: null when tool_calls present

        json tool_calls_arr = json::array();
        for (size_t i = 0; i <response.tool_calls.size(); ++i) {
            const auto& tc = response.tool_calls[i];
            tool_calls_arr.push_back({
                {"id",   "call_" + randomHex(8)},
                {"type", "function"},
                {"function", {
                    {"name",      tc.name},
                    {"arguments", tc.arguments.dump()}
                }}
            });
        }
        message["tool_calls"] = std::move(tool_calls_arr);
    } else {
        message["content"] = response.text;
    }

    json choice;
    choice["index"]         = 0;
    choice["message"]       = std::move(message);
    choice["finish_reason"] = finish_reason;
    choice["logprobs"]      = nullptr;

    const int prompt_tokens     = response.tokens_prompt;
    const int completion_tokens = response.tokens_generated;

    const json telemetry = buildTelemetry(response);
    auto result = json{
        {"id",      id},
        {"object",  "chat.completion"},
        {"created", created},
        {"model",   !response.model_id.empty() ? response.model_id
                    : (model_id.empty() ? response.model_used : model_id)},
        {"choices", json::array({std::move(choice)})},
        {"usage",   json{
            {"prompt_tokens",     prompt_tokens},
            {"completion_tokens", completion_tokens},
            {"total_tokens",      prompt_tokens + completion_tokens}
        }},
        {"system_fingerprint", nullptr},
        {"themis", {{"telemetry", telemetry}}}
    };
    if (response.placement_plan) {
        const auto& plan = *response.placement_plan;
        result["themis"]["plan"] = plan.toJson();
        result["themis"].update({
            {"model_id", plan.model_id},
            {"artifact_sha256", plan.artifact_sha256},
            {"quantization", plan.quantization},
            {"quantization_digest", plan.quantization_digest},
            {"placement", plan.placement_profile},
            {"attention", plan.attention},
            {"draft_strategy", plan.draft_strategy},
            {"decision_digest", plan.decision_digest},
            {"fallback_reason",
             plan.fallback_reason.empty() ? response.fallback_reason
                                          : plan.fallback_reason}
        });
    }
    return result;
}

json OpenAICompatAdapter::buildTelemetry(const InferenceResponse& response) {
    json result = json::object();
    result["model"] = response.model_id.empty() ? response.model_used : response.model_id;
    result["prompt_tokens"] = response.tokens_prompt;
    result["output_tokens"] = response.tokens_generated;
    result["e2e_ms"] = response.inference_time_ms > 0.0f
        ? static_cast<double>(response.inference_time_ms)
        : static_cast<double>(response.latency_ms);
    if (response.tokens_per_second > 0.0f) {
        result["output_tokens_per_second"] = response.tokens_per_second;
    }
    if (response.tokens_generated > 0 && response.inference_time_ms >= 0.0f) {
        result["tpot_ms"] =
            static_cast<double>(response.inference_time_ms) / response.tokens_generated;
    }

    const auto copyPrimitive = [&result](const json& source, const char* source_key,
                                         const char* target_key) {
        const auto it = source.find(source_key);
        if (it != source.end() &&
            (it->is_string() || it->is_number() || it->is_boolean())) {
            result[target_key] = *it;
        }
    };
    const auto copyAllowlisted = [&result, &copyPrimitive](const json& source) {
        copyPrimitive(source, "selected_model", "model");
        copyPrimitive(source, "artifact_digest", "artifact_digest");
        copyPrimitive(source, "artifact_sha256", "artifact_digest");
        copyPrimitive(source, "quantization", "quantization");
        copyPrimitive(source, "quantization_digest", "quantization_digest");
        copyPrimitive(source, "decision_digest", "decision_digest");
        copyPrimitive(source, "placement_reason", "placement_reason");
        copyPrimitive(source, "placement_reason_code", "placement_reason");
        copyPrimitive(source, "fallback_reason", "fallback_reason");
        copyPrimitive(source, "fallback_reason_code", "fallback_reason");
        copyPrimitive(source, "failure_reason", "failure_reason");
        copyPrimitive(source, "failure_reason_code", "failure_reason");
        copyPrimitive(source, "attention", "attention");
        copyPrimitive(source, "attention_mode", "attention");
        copyPrimitive(source, "draft_strategy", "draft_strategy");
        for (const char* key : {"model_bytes", "quantization_bytes", "ram_bytes",
                                "vram_bytes", "kv_bytes", "compute_bytes",
                                "ssd_bytes", "gpu_layers", "active_experts",
                                "expert_hits", "expert_misses",
                                "moe_cache_bytes", "moe_offload_bytes",
                                "proposal_count", "accepted_count",
                                "rejected_count", "net_yield", "oom",
                                "infeasible", "unsupported", "mismatch",
                                "page_in_bytes"}) {
            copyPrimitive(source, key, key);
        }
        copyPrimitive(source, "moe_cache_supported_bytes", "moe_cache_bytes");
        const auto devices = source.find("gpu_layers_per_device");
        if (devices != source.end() && devices->is_object()) {
            result["gpu_layers_per_device"] = json::object();
            for (const auto& [device, count] : devices->items()) {
                if (count.is_number_unsigned()) {
                    result["gpu_layers_per_device"][device] = count;
                }
            }
        }
    };

    if (response.metadata.is_object()) {
        for (const char* nested : {"telemetry", "placement"}) {
            const auto it = response.metadata.find(nested);
            if (it != response.metadata.end() && it->is_object()) {
                copyAllowlisted(*it);
            }
        }
        copyAllowlisted(response.metadata);
        const auto prefill = response.metadata.find("prefill_ms");
        if (prefill != response.metadata.end() && prefill->is_number()) {
            result["ttft_ms"] = *prefill;
        }
        const auto decode = response.metadata.find("decode_ms");
        if (decode != response.metadata.end() && decode->is_number() &&
            response.tokens_generated > 0) {
            result["tpot_ms"] =
                decode->get<double>() / response.tokens_generated;
        }
        const auto accepted = response.metadata.find("speculative_accepted");
        if (accepted != response.metadata.end() && accepted->is_number_unsigned()) {
            result["accepted_count"] = *accepted;
        }
    }
    if (response.placement_plan) {
        const auto& plan = *response.placement_plan;
        result["plan"] = plan.placement_profile;
        result["profile"] = plan.profile_id;
        result["fallback_from_profile"] = plan.fallback_from_profile_id;
        result["model"] = plan.model_id;
        result["artifact_digest"] = plan.artifact_sha256;
        result["quantization"] = plan.quantization;
        result["quantization_digest"] = plan.quantization_digest;
        result["host_inventory_generation"] =
            plan.host_inventory_generation;
        result["effective_backend"] = plan.effective_backend;
        result["effective_devices"] = plan.effective_devices;
        result["placement_reason"] = toString(plan.reason_code);
        result["decision_digest"] = plan.decision_digest;
        if (!plan.fallback_reason.empty()) {
            result["fallback_reason"] = plan.fallback_reason;
        }
        result["model_bytes"] = plan.artifact_file_bytes;
        result["quantization_bytes"] = plan.gguf_tensor_bytes;
        result["ram_bytes"] = plan.model_resident_ram_bytes;
        result["vram_bytes"] = std::accumulate(
            plan.model_bytes_per_device.begin(), plan.model_bytes_per_device.end(),
            std::uint64_t{0},
            [](std::uint64_t total, const auto& item) {
                return total + item.second;
            });
        result["kv_bytes"] = plan.maximum_kv_bytes;
        result["compute_bytes"] = plan.runtime_compute_buffer_bytes;
        result["ssd_bytes"] =
            plan.expected_model_file_io_bytes + plan.expected_page_io_bytes;
        result["gpu_layers_per_device"] = plan.gpu_layers_per_device;
        result["gpu_layers"] = std::accumulate(
            plan.gpu_layers_per_device.begin(),
            plan.gpu_layers_per_device.end(), std::uint64_t{0},
            [](std::uint64_t total, const auto& item) {
                return total + item.second;
            });
        result["devices"] = plan.effective_devices;
        result["attention"] = plan.attention;
        result["draft_strategy"] = plan.draft_strategy;
        result["active_experts"] = plan.resident_moe_experts;
        result["moe_cache_bytes"] = plan.moe_cache_size_bytes;
        result["moe_offload_bytes"] = plan.moe_resident_bytes;
    }
    if (!response.success) {
        if (response.multi_token_outcome &&
            response.multi_token_outcome->status != MultiTokenStatus::OK) {
            result["failure_reason"] =
                multiTokenStatusName(response.multi_token_outcome->status);
        } else if (!result.contains("failure_reason")) {
            result["failure_reason"] = "INFERENCE_FAILED";
        }
    }
    return result;
}

// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Build Stream Chunk.
 * @param[in] token Input parameter.
 * @param[in] completion_id Identifier of the completion.
 * @param[in] model_id Identifier of the model.
 * @param[in] created Input parameter.
 * @return Return value.
 * @details Calls: nowUnix(), json::array(), dump().
 */
std::string OpenAICompatAdapter::buildStreamChunk(
    const std::string& token,
    const std::string& completion_id,
    const std::string& model_id,
    int64_t created) {

    if (created == 0) {
      created = nowUnix();
    }

    json chunk{
        {"id",      completion_id},
        {"object",  "chat.completion.chunk"},
        {"created", created},
        {"model",   model_id},
        {"choices", json::array({
            json{
                {"index",         0},
                {"delta",         json{{"content", token}}},
                {"finish_reason", nullptr},
                {"logprobs",      nullptr}
            }
        })}
    };
    return "data: " + chunk.dump() + "\n\n";
}

// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Build Stream Final Chunk.
 * @param[in] completion_id Identifier of the completion.
 * @param[in] model_id Identifier of the model.
 * @param[in] created Input parameter.
 * @return Return value.
 * @details Calls: nowUnix(), json::array(), json::object(), dump().
 */
std::string OpenAICompatAdapter::buildStreamFinalChunk(
    const std::string& completion_id,
    const std::string& model_id,
    int64_t created,
    const json& telemetry) {

    if (created == 0) {
      created = nowUnix();
    }

    json chunk{
        {"id",      completion_id},
        {"object",  "chat.completion.chunk"},
        {"created", created},
        {"model",   model_id},
        {"choices", json::array({
            json{
                {"index",         0},
                {"delta",         json::object()},
                {"finish_reason", "stop"},
                {"logprobs",      nullptr}
            }
        })}
    };
    if (!telemetry.empty()) {
        chunk["themis"] = {{"telemetry", telemetry}};
    }
    return "data: " + chunk.dump() + "\n\n";
}

// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Build Stream Done.
 * @return Return value.
 * @details Implements buildStreamDone without additional internal calls.
 */
std::string OpenAICompatAdapter::buildStreamDone() {
    return "data: [DONE]\n\n";
}

// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Build Error.
 * @param[in] message Input parameter.
 * @param[in] type Input parameter.
 * @param[in] code Input parameter.
 * @return Return value.
 * @details Calls: empty(), std::move().
 */
json OpenAICompatAdapter::buildError(
    const std::string& message,
    const std::string& type,
    const std::string& code) {

    json err_obj;
    err_obj["message"] = message;
    err_obj["type"]    = type;
    err_obj["param"]   = nullptr;
    if (!code.empty()) {
        err_obj["code"] = code;
    } else {
        err_obj["code"] = nullptr;
    }
    return json{{"error", std::move(err_obj)}};
}

// ─────────────────────────────────────────────────────────────────────────────
// Private helpers
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Extract Prompts.
 * @param[in] messages Input parameter.
 * @param[in,out] system_prompt Input/output parameter.
 * @param[in,out] prompt Input/output parameter.
 * @return Return value.
 * @details Calls: is_object(), contains(), is_string(), is_array(), is_null(), has_value(), str(), empty().
 */
std::string OpenAICompatAdapter::extractPrompts(
    const json& messages,
    std::optional<std::string>& system_prompt,
    std::string& prompt) {

    // The first "system" role becomes system_prompt; all subsequent messages
    // are formatted into the prompt using a simple Human/Assistant convention
    // that works across the chat templates already used by the engine.
    std::ostringstream conv = {};
    bool first_non_system = true;

    for (const auto& msg : messages) {
        if (!msg.is_object()) {
            return "Each element of 'messages' must be an object";
        }
        if (!msg.contains("role") || !msg["role"].is_string()) {
            return "Each message must have a string 'role' field";
        }
        if (!msg.contains("content")) {
            return "Each message must have a 'content' field";
        }

        const std::string role = msg["role"].get<std::string>();

        // Content can be a string or an array of content parts (vision etc.)
        std::string content_text = {};
        const auto& content = msg["content"];
        if (content.is_string()) {
            content_text = content.get<std::string>();
        } else if (content.is_array()) {
            // Concatenate text parts only
            for (const auto& part : content) {
                if (part.is_object() &&
                    part.contains("type") && part["type"] == "text" &&
                    part.contains("text") && part["text"].is_string()) {
                    content_text += part["text"].get<std::string>();
                }
            }
        } else if (content.is_null()) {
            // tool result messages may have null content
            content_text = "";
        } else {
            return "Message 'content' must be a string, array, or null";
        }

        if (role == "system") {
            if (!system_prompt.has_value()) {
                system_prompt = content_text;
            } else {
                // Additional system messages are appended to the first
                *system_prompt += "\n" + content_text;
            }
        } else if (role == "user" || role == "human") {
            if (!first_non_system) {
                conv << "\n";
            }
            conv << "User: " << content_text;
            first_non_system = false;
        } else if (role == "assistant") {
            if (!first_non_system) {
                conv << "\n";
            }
            conv << "Assistant: " << content_text;
            first_non_system = false;
        } else if (role == "tool") {
            // Function call result — include as assistant context
            if (!first_non_system) {
                conv << "\n";
            }
            conv << "Tool result: " << content_text;
            first_non_system = false;
        }
        // Unknown roles are silently skipped to allow forward-compatibility
    }

    prompt = conv.str();

    // Guard: if all messages were system messages, prompt would be empty
    if (prompt.empty() && !system_prompt.has_value()) {
        return "No actionable messages found in 'messages' array";
    }

    return {};  // success
}

} // namespace llm
} // namespace themis
