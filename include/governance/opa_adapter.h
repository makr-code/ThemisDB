/**
 * @file opa_adapter.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include "governance/policy_engine.h"
#include <optional>
#include <string>
#include <unordered_map>
#include <functional>
#include <cstdint>

namespace themis {
namespace governance {

enum class OpaErrorType {
    kTimeout         = 0,  // Request exceeded timeout
    kMalformedResponse = 1,  // Response could not be parsed
    kNetworkError    = 2,  // Connection/network failure
    kInvalidPolicy   = 3,  // OPA policy error
    kUnknown         = 4,  // Other error
};

struct OpaError {
    OpaErrorType type = OpaErrorType::kUnknown;
    std::string message;
    int64_t timestamp_ms = 0;
};

class OpaAdapter : public PolicyEngine::IPolicyEvaluator {
public:
    struct Config {
        std::string endpoint_url = "http://localhost:8181";
        std::string policy_path  = "themis/governance/allow";
        long timeout_ms = 50;

        enum class EvalMode { REST, WASM };
        EvalMode mode = EvalMode::REST;

        std::string wasm_bundle_path;
    };

    /**
     * @brief Constructs a REST or injected-WASM OPA adapter.
     * @param[in] config Evaluator mode and endpoint/policy settings. REST fields
     *                   must be non-empty and `timeout_ms` must be positive.
     * @throws std::invalid_argument for invalid endpoint, policy path, or timeout.
     */
    explicit OpaAdapter(const Config& config);
    ~OpaAdapter() override;

    OpaAdapter(const OpaAdapter&)            = delete;
    OpaAdapter& operator=(const OpaAdapter&) = delete;
    OpaAdapter(OpaAdapter&&)                 = delete;
    OpaAdapter& operator=(OpaAdapter&&)      = delete;

    using WasmEvalFn = std::function<std::optional<PolicyDecision>(
        const std::unordered_map<std::string, std::string>& headers,
        const std::string& route)>;

    /**
     * @brief Installs the only local evaluator path supported in WASM mode.
     * @param[in] fn Non-owning invocation callback stored by value. An empty,
     *               throwing, or `nullopt` callback evaluation yields strict deny.
     * @note The callback must remain valid for the lifetime of any state it
     *       captures and execute synchronously.
     */
    void setWasmEvalFn(WasmEvalFn fn);

    /**
     * @brief Evaluates governance input using the selected evaluator mode.
     * @param[in] headers Request context forwarded to the evaluator.
     * @param[in] route Protected route or handler name.
     * @return A policy decision, or `nullopt` for unavailable/invalid REST
     *         evaluation. Explicit WASM mode never returns `nullopt`.
     * @note `PolicyEngine` converts selected-evaluator `nullopt` to strict deny.
     */
    std::optional<PolicyDecision> evaluate(
        const std::unordered_map<std::string, std::string>& headers,
        const std::string& route) const override;

    const Config& getConfig() const { return config_; }

private:
    Config config_;
    WasmEvalFn wasm_eval_fn_;

    /**
     * @brief Build Url.
     * @return Return value.
     */
    std::string buildUrl() const;

    static std::string buildRequestBody(
        const std::unordered_map<std::string, std::string>& headers,
        const std::string& route);

    /**
     * @brief Parse Opa Response.
     * @param[in] body Input parameter.
     * @return Return value.
     */
    static std::optional<PolicyDecision> parseOpaResponse(const std::string& body);

    // In WASM mode, only an injected evaluator can produce an allow decision.
    // If it is absent or fails, evaluation returns a strict deny decision;
    // REST/native evaluation is not substituted because it may represent a
    // different policy source.
    std::optional<PolicyDecision> evaluateWasm(
        const std::unordered_map<std::string, std::string>& headers,
        const std::string& route) const;
};

} // namespace governance
} // namespace themis
