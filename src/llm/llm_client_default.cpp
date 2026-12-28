/**
 * @file llm_client_default.cpp
 * @brief Default LLM client bound to the manager's exact configured runtime slot.
 *
 * Production path: LLMPluginManager::instance().generate() is called with an
 * InferenceRequest built from the GenerationOptions parameters.  The result is
 * mapped back to GenerationResult.
 * @author ThemisDB Team
 * @date 2026-06-18
 */

#include "llm/llm_client.h"
#include "llm/llm_plugin_manager.h"
#include <spdlog/spdlog.h>

namespace themis::llm {

namespace {

bool hasExactRuntime() {
    auto& manager = LLMPluginManager::instance();
    const auto runtime_slot_id = manager.serverRuntimeSlotId();
    if (runtime_slot_id.empty()) return false;
    const auto status = manager.getRuntimeSlotStatus(runtime_slot_id);
    return status && status->lifecycle == RuntimeSlotLifecycle::Ready;
}

} // namespace

class DefaultLLMClient : public LLMClient {
public:
    DefaultLLMClient() : ready_(true) {
        spdlog::debug("DefaultLLMClient initialized (exact runtime required)");
    }

    ~DefaultLLMClient() override = default;

    GenerationResult generate(
        const std::string& prompt,
        const GenerationOptions& options) override
    {
        GenerationResult result = {};
        if (!ready_) {
            result.error_message = "Client not ready";
            return result;
        }
        if (!hasExactRuntime()) {
            result.error_message =
                "No exact production runtime slot is configured";
            result.finish_reason = "error";
            return result;
        }

        InferenceRequest request;
        request.prompt = prompt;
        request.max_tokens = options.max_tokens;
        request.temperature = options.temperature;
        try {
            const auto response =
                LLMPluginManager::instance().generate(request);
            result.success = response.success;
            result.text = response.text;
            result.error_message = response.error_message;
            result.prompt_tokens = estimateTokens(prompt);
            result.completion_tokens = estimateTokens(response.text);
            result.finish_reason = response.success ? "stop" : "error";
            return result;
        } catch (const std::exception& error) {
            result.error_message = error.what();
            result.finish_reason = "error";
            return result;
        }
    }

    GenerationResult generateAQL(
        const std::string& nl_query,
        const std::string& schema_context,
        const GenerationOptions& options) override
    {
        spdlog::debug("LLM generating AQL for NL: '{}' (schema_context: {} chars)",
                      nl_query,schema_context.size());
        
        // Construct prompt from NL query + schema context
        std::string prompt = "Generate a ThemisDB AQL query for: " + nl_query;
        if (!schema_context.empty()) {
            prompt += "\n\nSchema:\n" + schema_context;
        }
        
        return generate(prompt, options);
    }
    
    size_t estimateTokens(const std::string& text) const override {
        // Rough heuristic: ~4 characters per token
        return (text.size() + 3) / 4;
    }
    
    std::string getProviderName() const override {
        return hasExactRuntime() ? "runtime_slot" : "unavailable";
    }
    
    bool isReady() const override {
        return ready_ && hasExactRuntime();
    }

private:
    bool ready_;
};

} // namespace themis::llm

/**
 * @brief Factory function for creating the default LLM client.
 * @return A shared pointer to the default LLMClient implementation.
 * @details This is the canonical factory symbol used by LLM wiring code.
 */
namespace themis::llm {
std::shared_ptr<LLMClient> createDefaultLLMClient() {
    return std::make_shared<DefaultLLMClient>();
}

// Compatibility alias for legacy callers that still reference the older
// snake_case helper from the aql integration layer.
std::shared_ptr<LLMClient> create_default_llm_client() {
    return createDefaultLLMClient();
}
} // namespace themis::llm
